// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing and the
// standalone test harness compiles it directly). See TranscriptStore.h / SESSIONS.md §6.
#define NOMINMAX
#include "TranscriptStore.h"

#include <windows.h>

#include <time.h> // _mkgmtime64 (ISO timestamp -> Unix epoch)

#include <algorithm>
#include <cstdint> // UINT64_MAX (PresenceProcStartToUnixMs's overflow guard)
#include <unordered_map>
#include <unordered_set>

#include "ClaudeSpawn.h" // ClaudeProjectsDir() — the live Claude transcript root
#include "Json.h" // transcript line parsing
#include "Persistence.h" // NormDirKey — filesystem-aware cwd comparison (Rule #8)
#include "ProcessInspect.h" // EncodeCwdToProjectDir — cwd -> project-dir leaf

namespace
{
    using namespace Agentmaster;

    // A corrupt/binary run with no newline must not wedge the scan cursor forever (the same
    // guard the SessionScanner's tail uses): past this many carried bytes, skip the run.
    constexpr size_t kForceConsumeBytes = 8u << 20;
    // Chunk size for the streaming scan (bounded memory even on multi-GB corpora).
    constexpr size_t kScanChunkBytes = 1u << 20;
    // Head/tail window ladder for the quick-facts reads. Single lines exceed 1 MiB in the real
    // corpus, and the literal tail is usually untimestamped state lines — grow until a
    // timestamped message is found or the cap is hit.
    constexpr int64_t kWindowLadder[] = { 64 << 10, 256 << 10, 1 << 20, 4 << 20, 16 << 20 };

    // FILETIME (100ns ticks since 1601) -> Unix epoch ms. 0 for a pre-epoch value.
    int64_t FileTimeToUnixMs(const FILETIME& ft)
    {
        ULARGE_INTEGER u{};
        u.HighPart = ft.dwHighDateTime;
        u.LowPart = ft.dwLowDateTime;
        if (u.QuadPart < 116444736000000000ULL)
        {
            return 0;
        }
        return static_cast<int64_t>((u.QuadPart - 116444736000000000ULL) / 10000ULL);
    }

    // UTF-8 bytes -> wide. Claude transcripts are UTF-8 .jsonl. Empty on empty/failure.
    std::wstring Utf8ToWide(const char* data, size_t len)
    {
        if (len == 0)
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, data, static_cast<int>(len), nullptr, 0);
        if (n <= 0)
        {
            return {};
        }
        std::wstring w(static_cast<size_t>(n), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, data, static_cast<int>(len), w.data(), n);
        return w;
    }

    // Collapse a (possibly multi-line) text to a single trimmed display line (the title shape).
    std::wstring FirstLineTrim(const std::wstring& s)
    {
        size_t i = 0;
        while (i < s.size() && (s[i] == L'\n' || s[i] == L'\r' || s[i] == L' ' || s[i] == L'\t'))
        {
            ++i;
        }
        size_t j = i;
        while (j < s.size() && s[j] != L'\n' && s[j] != L'\r')
        {
            ++j;
        }
        while (j > i && (s[j - 1] == L' ' || s[j - 1] == L'\t'))
        {
            --j;
        }
        return s.substr(i, j - i);
    }

    // Append `src` onto `dst` within a total-character budget (0 budget == extraction disabled).
    void AppendCapped(std::wstring& dst, std::wstring_view src, size_t maxChars)
    {
        if (maxChars == 0 || dst.size() >= maxChars || src.empty())
        {
            return;
        }
        if (!dst.empty())
        {
            dst.push_back(L' '); // block separator (keeps tokens from gluing across blocks)
        }
        const size_t room = maxChars - std::min(dst.size(), maxChars);
        dst.append(src.substr(0, std::min(src.size(), room)));
    }

    // A numeric `timestamp` from the oldest strata: >= 1e11 == epoch ms, >= 1e9 == epoch seconds.
    int64_t EpochNumToMs(double n)
    {
        if (n >= 1e11)
        {
            return static_cast<int64_t>(n);
        }
        if (n >= 1e9)
        {
            return static_cast<int64_t>(n) * 1000;
        }
        return 0;
    }

    // Open a transcript for shared reading (claude appends while we read — never block it).
    HANDLE OpenShared(const std::wstring& path)
    {
        return ::CreateFileW(path.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    }

    // Read a whole (small) file, capped. Empty on failure / oversize. Shared like OpenShared.
    std::string ReadFileWhole(const std::wstring& path, size_t maxBytes)
    {
        const HANDLE h = OpenShared(path);
        if (h == INVALID_HANDLE_VALUE)
        {
            return {};
        }
        LARGE_INTEGER sz{};
        ::GetFileSizeEx(h, &sz);
        if (sz.QuadPart < 0 || static_cast<uint64_t>(sz.QuadPart) > maxBytes)
        {
            ::CloseHandle(h);
            return {};
        }
        std::string bytes(static_cast<size_t>(sz.QuadPart), '\0');
        size_t off = 0;
        while (off < bytes.size())
        {
            DWORD got = 0;
            if (!::ReadFile(h, bytes.data() + off, static_cast<DWORD>(std::min<size_t>(bytes.size() - off, kScanChunkBytes)), &got, nullptr) || got == 0)
            {
                break;
            }
            off += got;
        }
        ::CloseHandle(h);
        bytes.resize(off);
        return bytes;
    }

    // Write text as UTF-8 via a temp file + atomic replace (a torn sidecar must never survive).
    bool WriteFileUtf8(const std::wstring& path, const std::wstring& text)
    {
        int n = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string bytes(static_cast<size_t>(n > 0 ? n : 0), '\0');
        if (n > 0)
        {
            ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), bytes.data(), n, nullptr, nullptr);
        }
        const std::wstring tmp = path + L".tmp";
        const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        DWORD w = 0;
        const BOOL ok = bytes.empty() ? TRUE : ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &w, nullptr);
        ::CloseHandle(h);
        if (!ok || w != bytes.size())
        {
            ::DeleteFileW(tmp.c_str());
            return false;
        }
        return ::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }

    // Read `want` bytes at `offset`. Returns the bytes actually read (short on EOF/error).
    std::string ReadAt(HANDLE h, int64_t offset, size_t want)
    {
        LARGE_INTEGER li{};
        li.QuadPart = offset;
        if (!::SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
        {
            return {};
        }
        std::string bytes(want, '\0');
        size_t off = 0;
        while (off < bytes.size())
        {
            DWORD got = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes.size() - off, kScanChunkBytes));
            if (!::ReadFile(h, bytes.data() + off, chunk, &got, nullptr) || got == 0)
            {
                break;
            }
            off += got;
        }
        bytes.resize(off);
        return bytes;
    }

    // Iterate the COMPLETE lines of a byte window: cb(lineBytes) per newline-terminated line
    // (CR trimmed, blanks skipped). When `includeFinalPartial`, the segment after the last '\n'
    // is also delivered (used when the window provably reaches EOF). Returns the byte count up
    // to and including the last consumed '\n'.
    template<typename CB>
    size_t ForEachLine(std::string_view bytes, bool includeFinalPartial, CB&& cb)
    {
        size_t consumed = 0;
        size_t start = 0;
        for (size_t i = 0; i <= bytes.size(); ++i)
        {
            const bool atEnd = (i == bytes.size());
            if (!atEnd && bytes[i] != '\n')
            {
                continue;
            }
            if (atEnd && !includeFinalPartial)
            {
                break;
            }
            std::string_view line = bytes.substr(start, i - start);
            if (!atEnd)
            {
                consumed = i + 1;
            }
            start = i + 1;
            while (!line.empty() && line.back() == '\r')
            {
                line.remove_suffix(1);
            }
            bool blank = true;
            for (const char c : line)
            {
                if (c != ' ' && c != '\t')
                {
                    blank = false;
                    break;
                }
            }
            if (!blank)
            {
                cb(line);
            }
            if (atEnd)
            {
                break;
            }
        }
        return consumed;
    }
}

namespace Agentmaster
{
    // ===== enumeration =======================================================================

    bool IsSessionIdStem(std::wstring_view stem)
    {
        if (stem.size() != 36)
        {
            return false;
        }
        for (size_t i = 0; i < 36; ++i)
        {
            const wchar_t c = stem[i];
            if (i == 8 || i == 13 || i == 18 || i == 23)
            {
                if (c != L'-')
                {
                    return false;
                }
            }
            else
            {
                const bool hex = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F');
                if (!hex)
                {
                    return false;
                }
            }
        }
        return true;
    }

    std::vector<TranscriptRef> EnumerateTranscriptsIn(std::wstring_view projectsDir, int64_t sinceUnixMs)
    {
        std::vector<TranscriptRef> out;
        if (projectsDir.empty())
        {
            return out;
        }
        const std::wstring root{ projectsDir };
        WIN32_FIND_DATAW fd{};
        const HANDLE hd = ::FindFirstFileW((root + L"\\*").c_str(), &fd);
        if (hd == INVALID_HANDLE_VALUE)
        {
            return out;
        }
        static const std::wstring ext = L".jsonl";
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            {
                continue;
            }
            const std::wstring leaf = fd.cFileName;
            if (leaf == L"." || leaf == L"..")
            {
                continue;
            }
            const std::wstring dir = root + L"\\" + leaf;
            WIN32_FIND_DATAW ff{};
            const HANDLE hf = ::FindFirstFileW((dir + L"\\*.jsonl").c_str(), &ff);
            if (hf == INVALID_HANDLE_VALUE)
            {
                continue; // a project dir with no transcripts (e.g. only memory/) — or swept mid-walk
            }
            do
            {
                if (ff.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                {
                    continue;
                }
                const std::wstring name = ff.cFileName;
                if (name.size() <= ext.size())
                {
                    continue;
                }
                const std::wstring stem = name.substr(0, name.size() - ext.size());
                if (!IsSessionIdStem(stem))
                {
                    continue; // legacy agent-*.jsonl / anything that is not a session transcript
                }
                const int64_t mtime = FileTimeToUnixMs(ff.ftLastWriteTime);
                if (sinceUnixMs > 0 && mtime < sinceUnixMs)
                {
                    continue; // mtime >= last-activity always, so this never drops an in-window session
                }
                TranscriptRef r;
                r.sessionId = stem;
                r.path = dir + L"\\" + name;
                r.projectDirLeaf = leaf;
                r.sizeBytes = (static_cast<int64_t>(ff.nFileSizeHigh) << 32) | static_cast<int64_t>(ff.nFileSizeLow);
                r.mtimeMs = mtime;
                r.birthMs = FileTimeToUnixMs(ff.ftCreationTime);
                out.push_back(std::move(r));
            } while (::FindNextFileW(hf, &ff));
            ::FindClose(hf);
        } while (::FindNextFileW(hd, &fd));
        ::FindClose(hd);

        std::sort(out.begin(), out.end(), [](const TranscriptRef& a, const TranscriptRef& b) {
            return a.mtimeMs > b.mtimeMs; // newest-activity first (superset order; refine per-row)
        });
        return out;
    }

    std::vector<TranscriptRef> EnumerateTranscripts(int64_t sinceUnixMs)
    {
        return EnumerateTranscriptsIn(ClaudeProjectsDir(), sinceUnixMs);
    }

    // ===== pure line-level primitives ========================================================

    int64_t ParseTranscriptTimestamp(std::wstring_view ts)
    {
        if (ts.empty())
        {
            return 0;
        }
        // Pure-digit epoch (oldest strata): >= 12 digits == ms, 9-11 == seconds.
        bool digits = true;
        for (const wchar_t c : ts)
        {
            if (c < L'0' || c > L'9')
            {
                digits = false;
                break;
            }
        }
        if (digits)
        {
            if (ts.size() >= 12 && ts.size() <= 17)
            {
                return static_cast<int64_t>(::wcstoll(std::wstring{ ts }.c_str(), nullptr, 10));
            }
            if (ts.size() >= 9 && ts.size() <= 11)
            {
                return static_cast<int64_t>(::wcstoll(std::wstring{ ts }.c_str(), nullptr, 10)) * 1000;
            }
            return 0;
        }
        // ISO-8601: YYYY-MM-DDTHH:MM:SS[.fff...][Z] (every recent transcript line is ISO-Z).
        if (ts.size() < 19 || ts[4] != L'-' || ts[7] != L'-' || (ts[10] != L'T' && ts[10] != L' ') || ts[13] != L':' || ts[16] != L':')
        {
            return 0;
        }
        const auto num = [&ts](size_t off, size_t len) -> int {
            int v = 0;
            for (size_t i = off; i < off + len; ++i)
            {
                if (ts[i] < L'0' || ts[i] > L'9')
                {
                    return -1;
                }
                v = v * 10 + (ts[i] - L'0');
            }
            return v;
        };
        const int Y = num(0, 4), M = num(5, 2), D = num(8, 2), h = num(11, 2), m = num(14, 2), s = num(17, 2);
        if (Y < 1970 || M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || s < 0 || s > 60)
        {
            return 0;
        }
        struct tm tmv
        {
        };
        tmv.tm_year = Y - 1900;
        tmv.tm_mon = M - 1;
        tmv.tm_mday = D;
        tmv.tm_hour = h;
        tmv.tm_min = m;
        tmv.tm_sec = s;
        const __time64_t secs = ::_mkgmtime64(&tmv);
        if (secs < 0)
        {
            return 0;
        }
        int64_t ms = 0;
        if (ts.size() > 19 && ts[19] == L'.')
        {
            int frac = 0, n = 0;
            for (size_t i = 20; i < ts.size() && n < 3 && ts[i] >= L'0' && ts[i] <= L'9'; ++i, ++n)
            {
                frac = frac * 10 + (ts[i] - L'0');
            }
            while (n > 0 && n < 3)
            {
                frac *= 10;
                ++n;
            }
            ms = frac;
        }
        return static_cast<int64_t>(secs) * 1000 + ms;
    }

    bool IsNoiseUserPrompt(std::wstring_view prompt)
    {
        size_t i = 0;
        while (i < prompt.size() && (prompt[i] == L' ' || prompt[i] == L'\t' || prompt[i] == L'\n' || prompt[i] == L'\r'))
        {
            ++i;
        }
        const std::wstring_view p = prompt.substr(i);
        static constexpr std::wstring_view kNoise[] = {
            L"<command-name>", // slash-command echo
            L"<command-message>", // slash-command echo (message form)
            L"<local-command", // local command stdout/caveat wrappers
            L"<bash-input>", // ! bash passthrough echo
            L"<bash-stdout>",
            L"<bash-stderr>",
            L"<task-notification>", // background-task completion notification (post-2.1 schema)
            L"<bash-notification>", // background-BASH completion wake — the shell twin of
            // <task-notification> (`<bash-notification> <shell-id>…</shell-id> <output-file>…`,
            // 14 non-meta user rows corpus-wide, 2026-07-16 sweep). The SUMMARY filter
            // (SeIsCommandNoise) always listed it; THIS list never did, so a background shell's
            // completion echo could back-fill as a Typed row and — pre the parser's noise skip —
            // read as a turn event. Its wake turn is real: state rides the hook / assistant lines.
            L"<system-reminder", // injected reminder context
            L"<teammate-message", // agent-team traffic — the BARE wrapper: the OLDER delivery strata
            // inject the <teammate-message …> block with NO preamble line (corpus-audited: 486 such
            // deliveries across the March-2026 teams), so this prefix IS load-bearing, not just a belt.
            L"Another Claude session sent a message:", // ...and the NEWER strata's shape: Claude Code
            // (~2.1.x) prefixes the wrapper block with this preamble line — BOTH wrapper kinds ride it:
            // <teammate-message> (21 such deliveries in the teams audit) AND <agent-message> (2/2 of the
            // corpus's agent-report TRANSCRIPT rows are preambled — the bare entry below carries their
            // WIRE shape). 0 leaks across all strata, and a human prompt that merely MENTIONS a wrapper
            // tag mid-text is kept — prefix-anchored, never substring. A title / prompt-list is the
            // USER's framing, so NO teammate/agent message belongs there (idle_notification protocol AND
            // a delivered report alike) — none is a human prompt. (The SUMMARY filter SeIsCommandNoise
            // is narrower: it keeps a real teammate report and drops only the JSON protocol envelope.)
            L"<agent-message", // an AGENT'S message wrapper — the subagent analog of <teammate-message>.
            // The two SEAMS see two shapes of the SAME delivery: the UserPromptSubmit HOOK PAYLOAD is
            // the bare `<agent-message from="<name>">` block — this prefix guards the wire/Typed seam
            // (2 such rows were PERSISTED as Typed prompts in the dev registry by the pre-gate code —
            // the /code-review finder agents) — while the TRANSCRIPT user row of those same deliveries
            // carries the "Another Claude session sent a message:" preamble (corpus scan: 2/2 preambled,
            // 0 bare transcript rows), caught by the preamble entry above for the transcript readers
            // (titles / prompt lists / the scanner back-fill). (Plain background-task completions arrive
            // as <task-notification>, above — 79 persisted in the prod registry, 1188 transcript rows
            // corpus-wide.)
            L"Caveat:", // the injected caveat preamble
            L"[Request interrupted", // Esc-interrupt control markers (both variants)
        };
        for (const auto n : kNoise)
        {
            if (p.size() >= n.size() && p.substr(0, n.size()) == n)
            {
                return true;
            }
        }
        return false;
    }

    std::wstring PickDisplayTitle(std::wstring_view customTitle, std::wstring_view aiTitle, std::wstring_view summary, std::wstring_view firstPrompt)
    {
        if (!customTitle.empty())
        {
            return std::wstring{ customTitle };
        }
        if (!aiTitle.empty())
        {
            return std::wstring{ aiTitle };
        }
        if (!summary.empty())
        {
            return std::wstring{ summary };
        }
        return std::wstring{ firstPrompt };
    }

    TranscriptLineFacts ClassifyTranscriptLine(std::wstring_view line, size_t maxUserTextChars, size_t maxAgentTextChars)
    {
        TranscriptLineFacts f;
        const auto parsed = json::Parse(line);
        if (!parsed || parsed->type != json::Value::Type::Obj)
        {
            return f; // not a JSON object line — tolerate anything (Other)
        }
        const auto& obj = *parsed;

        // Envelope facts present on most line shapes.
        if (const auto* ts = obj.Find(L"timestamp"))
        {
            if (ts->type == json::Value::Type::Str)
            {
                f.timestampMs = ParseTranscriptTimestamp(ts->str);
            }
            else if (ts->type == json::Value::Type::Num)
            {
                f.timestampMs = EpochNumToMs(ts->num); // oldest strata carried epoch numbers
            }
        }
        f.uuid = obj.StrAt(L"uuid"); // the tree-node id (empty on state/marker lines) — feeds onActiveBranch
        f.sidechain = obj.BoolAt(L"isSidechain");
        f.cwd = obj.StrAt(L"cwd");
        f.gitBranch = obj.StrAt(L"gitBranch");
        if (const auto* fk = obj.Find(L"forkedFrom"); fk && fk->type == json::Value::Type::Obj)
        {
            f.forkedFromId = fk->StrAt(L"sessionId");
        }

        const std::wstring type = obj.StrAt(L"type");
        if (type == L"user")
        {
            f.meta = obj.BoolAt(L"isMeta") || obj.BoolAt(L"isCompactSummary");
            const auto* msg = obj.Find(L"message");
            const auto* content = (msg && msg->type == json::Value::Type::Obj) ? msg->Find(L"content") : nullptr;
            bool toolResult = false;
            std::wstring prompt;
            if (content && content->type == json::Value::Type::Str)
            {
                prompt = content->str;
            }
            else if (content && content->type == json::Value::Type::Arr)
            {
                for (const auto& blk : content->arr)
                {
                    if (blk.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const std::wstring bt = blk.StrAt(L"type");
                    if (bt == L"tool_result")
                    {
                        toolResult = true;
                        // The tool's output is AGENT-side searchable text (the 🤖 scope).
                        const auto* rc = blk.Find(L"content");
                        if (rc && rc->type == json::Value::Type::Str)
                        {
                            AppendCapped(f.agentText, rc->str, maxAgentTextChars);
                        }
                        else if (rc && rc->type == json::Value::Type::Arr)
                        {
                            for (const auto& rb : rc->arr)
                            {
                                if (rb.type == json::Value::Type::Obj && rb.StrAt(L"type") == L"text")
                                {
                                    AppendCapped(f.agentText, rb.StrAt(L"text"), maxAgentTextChars);
                                }
                            }
                        }
                    }
                    else if (bt == L"text")
                    {
                        prompt += blk.StrAt(L"text");
                    }
                }
            }
            if (toolResult)
            {
                f.kind = TranscriptLineKind::UserToolResult;
                // The structured per-tool mirror (stdout/stderr/content) rides the same line.
                if (const auto* tur = obj.Find(L"toolUseResult"))
                {
                    if (tur->type == json::Value::Type::Str)
                    {
                        AppendCapped(f.agentText, tur->str, maxAgentTextChars);
                    }
                    else if (tur->type == json::Value::Type::Obj)
                    {
                        for (const auto key : { L"stdout", L"stderr", L"content" })
                        {
                            if (const auto* v = tur->Find(key); v && v->type == json::Value::Type::Str)
                            {
                                AppendCapped(f.agentText, v->str, maxAgentTextChars);
                            }
                        }
                    }
                }
            }
            else
            {
                f.kind = TranscriptLineKind::UserPrompt;
                if (!f.meta && IsNoiseUserPrompt(prompt))
                {
                    f.meta = true; // a control marker, not a human message
                }
                if (!f.meta && !f.sidechain && !prompt.empty())
                {
                    AppendCapped(f.userText, prompt, maxUserTextChars);
                }
            }
        }
        else if (type == L"assistant")
        {
            f.kind = TranscriptLineKind::Assistant;
            const auto* msg = obj.Find(L"message");
            // Context occupancy from message.usage (input + cache_creation + cache_read + output) ≈
            // the size of the request that produced this line; cache_read carries the whole
            // conversation forward, so one assistant block reflects the current context size. The
            // NEWEST assistant line wins downstream (AccumulateTranscriptStats). Mirrors the scanner's
            // ParseTranscriptDelta (SessionScanner.cpp) so the board card + this on-disk index agree.
            if (msg && msg->type == json::Value::Type::Obj)
            {
                if (const auto* usage = msg->Find(L"usage"); usage && usage->type == json::Value::Type::Obj)
                {
                    f.contextTokens = usage->I64At(L"input_tokens") +
                                      usage->I64At(L"cache_creation_input_tokens") +
                                      usage->I64At(L"cache_read_input_tokens") +
                                      usage->I64At(L"output_tokens");
                }
            }
            const auto* content = (msg && msg->type == json::Value::Type::Obj) ? msg->Find(L"content") : nullptr;
            if (content && content->type == json::Value::Type::Arr)
            {
                for (const auto& blk : content->arr)
                {
                    if (blk.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const std::wstring bt = blk.StrAt(L"type");
                    if (bt == L"text")
                    {
                        AppendCapped(f.agentText, blk.StrAt(L"text"), maxAgentTextChars);
                    }
                    else if (bt == L"thinking")
                    {
                        AppendCapped(f.agentText, blk.StrAt(L"thinking"), maxAgentTextChars);
                    }
                    else if (bt == L"tool_use")
                    {
                        ++f.toolUses;
                        AppendCapped(f.agentText, blk.StrAt(L"name"), maxAgentTextChars);
                        if (const auto* in = blk.Find(L"input"); in && in->type == json::Value::Type::Obj)
                        {
                            if (maxAgentTextChars != 0 && f.agentText.size() < maxAgentTextChars)
                            {
                                AppendCapped(f.agentText, json::Dump(*in), maxAgentTextChars);
                            }
                            // Tool-touched paths (the 📁/📄 search scopes): the canonical path
                            // keys across Read/Edit/Write/NotebookEdit/Grep/Glob inputs.
                            for (const auto key : { L"file_path", L"notebook_path", L"path" })
                            {
                                if (f.toolPaths.size() >= 8)
                                {
                                    break;
                                }
                                const std::wstring p = in->StrAt(key);
                                if (!p.empty() && p.size() <= 512)
                                {
                                    f.toolPaths.push_back(p);
                                }
                            }
                            // Absolute paths MINED from a shell tool's `command` string
                            // (ExtractPathsFromText — quoted paths free-form; unquoted tolerate ONE
                            // interior space, only inside a folder name a later separator confirms):
                            // `cd`/`cat`/compiler/git arguments are REAL touched paths the canonical
                            // fields above never carry, so they now feed the 📁/📄 scopes and the
                            // inferred-workdir vote too. Same 8/line cap; deduped downstream
                            // (AccumulateTranscriptStats' case-insensitive union).
                            if (f.toolPaths.size() < 8)
                            {
                                const std::wstring cmd = in->StrAt(L"command");
                                if (!cmd.empty())
                                {
                                    for (auto& mined : ExtractPathsFromText(cmd, 8 - f.toolPaths.size()))
                                    {
                                        f.toolPaths.push_back(std::move(mined));
                                    }
                                }
                            }
                        }
                    }
                }
            }
            else if (content && content->type == json::Value::Type::Str)
            {
                AppendCapped(f.agentText, content->str, maxAgentTextChars); // oldest strata: plain string content
            }
        }
        else if (type == L"system")
        {
            f.kind = TranscriptLineKind::System;
            AppendCapped(f.agentText, obj.StrAt(L"content"), maxAgentTextChars); // away_summary / api_error / local_command bodies
            // Agentmaster (HOOKS.md "Compaction" — the stale "Ctx" column): a /compact (manual or auto)
            // summarizes the conversation IN PLACE, and its boundary line records the context it left
            // behind (compactMetadata.postTokens; absent on older builds -> 0 -> no value). Carried as THIS
            // line's context so AccumulateTranscriptStats' forward fold lets the boundary supersede the
            // pre-compaction assistant usage — and a later assistant line supersede the boundary in turn.
            if (obj.StrAt(L"subtype") == L"compact_boundary")
            {
                if (const auto* md = obj.Find(L"compactMetadata"); md && md->type == json::Value::Type::Obj)
                {
                    f.contextTokens = md->I64At(L"postTokens");
                    if (f.contextTokens < 0)
                    {
                        f.contextTokens = 0; // a malformed negative is "no value", never a context size
                    }
                }
            }
        }
        else if (type == L"attachment")
        {
            f.kind = TranscriptLineKind::Attachment; // payload deliberately NOT extracted (injected context)
        }
        else if (type == L"custom-title")
        {
            f.kind = TranscriptLineKind::CustomTitle;
            f.title = FirstLineTrim(obj.StrAt(L"customTitle"));
        }
        else if (type == L"ai-title")
        {
            f.kind = TranscriptLineKind::AiTitle;
            f.title = FirstLineTrim(obj.StrAt(L"aiTitle"));
        }
        else if (type == L"summary")
        {
            f.kind = TranscriptLineKind::Summary;
            f.title = FirstLineTrim(obj.StrAt(L"summary"));
        }
        else if (type == L"queue-operation")
        {
            f.kind = TranscriptLineKind::QueueOperation;
        }
        else if (type == L"file-history-snapshot")
        {
            f.kind = TranscriptLineKind::FileHistorySnapshot;
        }
        return f;
    }

    // ===== active-branch (revert-aware) reconstruction =======================================

    // Agentmaster (UI_THREAD.md §20i, item 6 — the incremental summary analysis): ActiveBranchUuids' PASS 1 is
    // BranchGraph::FeedLine and its post-pass work (the pre-boundary leaves, the stale-marker extension, the upward walk)
    // is BranchGraph::ActiveUuids, so a growing transcript keeps its graph and feeds only its new lines. ActiveBranchUuids
    // is a fresh graph fed every line of its text: one implementation, so the two cannot drift. The comments below are
    // the original pass's, moved with its code.
    //
    // Pass 1: index every tree node's UPWARD edges, and track the LAST `leafUuid` marker (file
    // order => the authoritative current leaf). EVERY uuid-bearing line is a node, INCLUDING
    // attachment lines (skill_listing / file snippets injected mid-turn) — they are pass-through
    // hops in the chain, so omitting them would break the walk at the first one. Also track the
    // PHYSICAL TAIL (the last uuid-bearing line) and whether any node was written AFTER the last
    // leafUuid marker — the stale-marker extension below needs both.
    //
    // Agentmaster (HOOKS.md "Compaction" — the walk CROSSES compactions). A /compact (manual or auto)
    // is IN-PLACE — same file, same id — and its system/compact_boundary line is written with a NULL
    // parentUuid (the post-compaction chain starts there), so a walk over parentUuid alone stopped at
    // every boundary and orphaned the whole conversation before it (99.2% of the pre-compaction typed
    // prompts measured off-branch over the 193 compacted transcripts on this machine). A node's upward
    // edges are therefore:
    //   * its parentUuid, from EVERY occurrence of the uuid — a legacy resume (Claude Code <= 2.1.147)
    //     re-appended whole histories, and a partial compaction re-links preserved messages, so one
    //     uuid can carry more than one parent; the union keeps each of them reachable;
    //   * for a COMPACTION ROOT (a null parentUuid on a system/compact_boundary, or on any line that
    //     declares a logicalParentUuid) — CROSSING edges into the conversation it summarized:
    //       - every preserved message it names (compactMetadata.preservedMessages.uuids/allUuids,
    //         preservedSegment.headUuid/tailUuid): a partial compaction keeps those verbatim, and an
    //         auto-compaction writes the preserved TAIL after the summary, so that tail alone never
    //         leads back;
    //       - its logicalParentUuid (the last message before the compaction; sometimes never
    //         written to disk);
    //       - the PRE-BOUNDARY LEAF: the last node written before the boundary when one followed the
    //         last leafUuid marker (the stale-marker rule below), else that marker's leaf — which is
    //         what reaches the middle a "summarize from here" partial compaction folded away (its
    //         logical parent + preserved list name only the EARLY messages it kept).
    // A rewound-away branch is never an ancestor of any of these, so it stays excluded. Measured: the
    // off-branch share fell to 11.0%, 225 of the remaining 233 prompts hang off a live node (genuine
    // rewinds), and no prompt the parentUuid-only walk kept is ever dropped.

    uint32_t BranchGraph::_Intern(const std::wstring& uuid)
    {
        const auto [it, inserted] = _ids.try_emplace(uuid, static_cast<uint32_t>(_entries.size()));
        if (inserted)
        {
            try
            {
                _uuidOf.push_back(&it->first); // the key's address is stable: the map never erases, a rehash keeps elements
                _entries.emplace_back();
            }
            catch (...)
            {
                // Rethrown, not swallowed (Rule #18 is about a swallowed one): first keep the three in step — an id always has
                // its uuid and its entry — so the graph stays usable after the failure.
                if (_uuidOf.size() > _entries.size())
                {
                    _uuidOf.pop_back();
                }
                _ids.erase(it);
                throw;
            }
            _uuidChars += uuid.size();
        }
        return it->second;
    }

    void BranchGraph::_AddEdge(uint32_t node, const std::wstring& target)
    {
        if (target.empty() || target == *_uuidOf[node])
        {
            return; // no edge (a true root's null parent) / a self-reference (malformed)
        }
        const uint32_t to = _Intern(target);
        auto& edges = _entries[node].up; // taken after _Intern, which may grow the entries
        if (std::find(edges.begin(), edges.end(), to) == edges.end())
        {
            edges.push_back(to); // a verbatim re-append repeats the same edge: keep it once
            ++_edgeCount;
        }
    }

    void BranchGraph::FeedLine(const json::Value& obj, uint64_t lineOrdinal)
    {
        if (obj.type != json::Value::Type::Obj)
        {
            return; // the pass only ever read JSON objects
        }
        if (const std::wstring lu = obj.StrAt(L"leafUuid"); !lu.empty())
        {
            _leaf = _Intern(lu); // a `last-prompt` (or bare leafUuid) line advances the current leaf
            _nodeAfterMarker = false; // this marker supersedes; nothing seen after it yet
        }
        if (const std::wstring u = obj.StrAt(L"uuid"); !u.empty())
        {
            // Register the node even when it has no upward edge (a true root); its first line is remembered at the first
            // sighting only (a re-written copy keeps the authentic position). The uuid may have been met before as an edge's
            // target or a marker's leaf: it becomes a NODE only now.
            const uint32_t id = _Intern(u);
            const bool firstSighting = !_entries[id].isNode;
            if (firstSighting)
            {
                _entries[id].isNode = true;
                _entries[id].firstLine = lineOrdinal;
                ++_nodeCount;
            }
            // parentUuid "" (StrAt returns "" for a JSON null/absent) == a chain ROOT.
            const std::wstring p = obj.StrAt(L"parentUuid");
            _AddEdge(id, p);
            if (p.empty())
            {
                const std::wstring lp = obj.StrAt(L"logicalParentUuid");
                if (!lp.empty() || obj.StrAt(L"subtype") == L"compact_boundary")
                {
                    // A COMPACTION ROOT: cross into the conversation it summarized (see the header).
                    _AddEdge(id, lp);
                    if (const auto* md = obj.Find(L"compactMetadata"); md && md->type == json::Value::Type::Obj)
                    {
                        if (const auto* pm = md->Find(L"preservedMessages"); pm && pm->type == json::Value::Type::Obj)
                        {
                            for (const wchar_t* key : { L"uuids", L"allUuids" })
                            {
                                if (const auto* list = pm->Find(key); list && list->type == json::Value::Type::Arr)
                                {
                                    for (const auto& item : list->arr)
                                    {
                                        if (item.type == json::Value::Type::Str)
                                        {
                                            _AddEdge(id, item.str);
                                        }
                                    }
                                }
                            }
                        }
                        if (const auto* ps = md->Find(L"preservedSegment"); ps && ps->type == json::Value::Type::Obj)
                        {
                            _AddEdge(id, ps->StrAt(L"headUuid"));
                            _AddEdge(id, ps->StrAt(L"tailUuid"));
                        }
                    }
                    if (firstSighting)
                    {
                        _preBoundaryOf.emplace_back(id, PreBoundaryLeaf{ _leaf, _mainTail, _nodeAfterMarker });
                    }
                }
            }
            _tail = id;
            if (!obj.BoolAt(L"isSidechain"))
            {
                _mainTail = id;
            }
            _nodeAfterMarker = true; // a real node was written after the last marker
        }
    }

    std::vector<bool> BranchGraph::_Walk() const
    {
        // Resolve each compaction root's PRE-BOUNDARY LEAF now that every node is known: the tail written
        // after the last marker continues that marker's branch (a rewind writes its own newer marker —
        // the invariant the stale-marker extension below rests on), else the marker names the leaf; a
        // candidate that is not a node of this file (a copy whose history lives in another file) adds no
        // edge. Always added, never only as a fallback: it is the one edge that reaches the middle of a
        // "summarize from here" compaction, and on an ordinary one it lands on the same chain as the
        // logical parent (a no-op for the result).
        // Agentmaster (item 6): resolved into a LOCAL map at every call, never stored into the nodes — which candidate is a
        // KNOWN node depends on every line fed so far, so a later line may change the edge (the whole-text pass resolved it
        // once, after its last line; resolving at every call gives exactly that answer for the lines fed). A walk reads a
        // node's own edges, then its resolved pre-boundary edge: reachability is all either walk computes, so an edge
        // already among the node's own (the pass's addEdge kept it once) changes nothing.
        std::unordered_map<uint32_t, uint32_t> preEdge;
        for (const auto& [root, pre] : _preBoundaryOf)
        {
            const bool tailKnown = pre.tailBefore != kNoId && _entries[pre.tailBefore].isNode;
            const bool markerKnown = pre.markerLeaf != kNoId && _entries[pre.markerLeaf].isNode;
            uint32_t target = kNoId;
            if (pre.nodeAfterMarker && tailKnown)
            {
                target = pre.tailBefore;
            }
            else if (markerKnown)
            {
                target = pre.markerLeaf;
            }
            else if (tailKnown)
            {
                target = pre.tailBefore;
            }
            if (target != kNoId && target != root) // _AddEdge's rule: no self-reference
            {
                preEdge.emplace(root, target);
            }
        }
        const auto pushUp = [this, &preEdge](uint32_t node, std::vector<uint32_t>& pending) {
            const auto& up = _entries[node].up;
            pending.insert(pending.end(), up.begin(), up.end());
            if (const auto pe = preEdge.find(node); pe != preEdge.end())
            {
                pending.push_back(pe->second);
            }
        };

        std::vector<bool> marks;
        // No leaf marker, OR the leaf names a node that isn't present (a truncated read, or a
        // stratum that never wrote markers) => return EMPTY so the caller keeps every line. NEVER
        // return a partial set built from an unknown leaf — that would wrongly orphan the whole file.
        if (_leaf == kNoId || !_entries[_leaf].isNode)
        {
            return marks;
        }
        // STALE-MARKER EXTENSION: the `leafUuid` marker records the tip as of the LAST `last-prompt`
        // event, but ONE turn keeps producing assistant/tool lines after that — a mid-turn attachment
        // / context-refresh writes the marker, then the SAME turn streams more (assistant text, a
        // tool_use, its tool_result, more text). So the marker routinely UNDERSHOOTS the real live
        // tip, and walking from it would orphan the true final assistant message. Extend the anchor
        // to the PHYSICAL TAIL when (a) a node was written after the last marker AND (b) that tail
        // descends from the marked leaf (the turn continued THIS branch — a rewind would have written
        // its OWN newer marker, so post-marker content is never a fork). A rewind-then-STOP is the
        // mirror case and stays correct: its marker is written AFTER the now-abandoned tail (no node
        // follows it => nodeAfterMarker=false), so the anchor stays on the marker's live branch and
        // the abandoned tail is excluded. [the 80bdb9f0 report: a purely linear conversation whose
        // last `last-prompt` sat 6 lines before the real final assistant message, so every
        // Transcript / Summary / Followup reader dropped the true closing answer.]
        uint32_t anchor = _leaf;
        if (_nodeAfterMarker && _tail != kNoId && _tail != _leaf)
        {
            // Agentmaster (HOOKS.md "Compaction"): this search follows EVERY upward edge, compaction
            // crossings included. A marker written before an auto-compaction while the same turn keeps
            // streaming after it is the common shape; stopping at the boundary missed the leaf, so the
            // anchor stayed pre-compaction and the whole live post-compaction tail read as off-branch.
            std::vector<bool> up(_entries.size(), false); // visited marks: the cycle guard of the upward search
            std::vector<uint32_t> pending{ _tail };
            while (!pending.empty())
            {
                const uint32_t c = pending.back();
                pending.pop_back();
                if (up[c])
                {
                    continue;
                }
                up[c] = true;
                if (c == _leaf)
                {
                    anchor = _tail; // the tail is a descendant of the marked leaf => it IS the live tip
                    break;
                }
                pushUp(c, pending);
            }
            // Not found anywhere above the tail => a root off the marked branch: keep the marker (safety).
        }
        // Pass 2: every node reachable UPWARD from the anchor — parent edges, compaction crossings. The
        // mark test is the cycle guard (a malformed loop — e.g. a logical parent pointing at the
        // boundary's own descendant, which a copied continuation file really writes — stops instead of
        // spinning); an edge to a uuid that is not a node of this file is marked too (as the
        // single-parent walk always kept it in the set) and simply has nothing above it.
        marks.assign(_entries.size(), false);
        std::vector<uint32_t> pending{ anchor };
        while (!pending.empty())
        {
            const uint32_t c = pending.back();
            pending.pop_back();
            if (marks[c])
            {
                continue;
            }
            marks[c] = true;
            pushUp(c, pending);
        }
        return marks;
    }

    std::unordered_set<std::wstring> BranchGraph::ActiveUuids() const
    {
        const std::vector<bool> marks = _Walk();
        std::unordered_set<std::wstring> active;
        for (size_t id = 0; id < marks.size(); ++id)
        {
            if (marks[id])
            {
                active.insert(*_uuidOf[id]);
            }
        }
        return active;
    }

    std::vector<bool> BranchGraph::ActiveMarks() const
    {
        return _Walk();
    }

    uint32_t BranchGraph::IdOf(const std::wstring& uuid) const noexcept
    {
        const auto it = _ids.find(uuid);
        return it == _ids.end() ? kNoId : it->second;
    }

    uint64_t BranchGraph::FirstLineOf(const std::wstring& uuid) const noexcept
    {
        return FirstLineOfId(IdOf(uuid));
    }

    uint64_t BranchGraph::FirstLineOfId(uint32_t id) const noexcept
    {
        return id < _entries.size() ? _entries[id].firstLine : UINT64_MAX; // UINT64_MAX for kNoId and a non-node alike
    }

    size_t BranchGraph::EstimatedBytes() const noexcept
    {
        // Per uuid: its key (a std::wstring and its characters), a hash-table node and bucket, its Entry and its pointer; per
        // edge: one id. Approximate by design (the analysis cache budgets with it), and O(1): the counts are kept as fed.
        return _ids.size() * (sizeof(std::wstring) + sizeof(uint32_t) + 48 + sizeof(Entry) + sizeof(const std::wstring*)) +
               _uuidChars * sizeof(wchar_t) + _edgeCount * sizeof(uint32_t) +
               _preBoundaryOf.capacity() * sizeof(std::pair<uint32_t, PreBoundaryLeaf>);
    }

    std::unordered_set<std::wstring> ActiveBranchUuids(std::wstring_view transcriptText)
    {
        // A fresh graph fed every line of the text (the old pass 1, moved into BranchGraph::FeedLine), then its walk
        // (BranchGraph::ActiveUuids). Every non-empty line counts toward the ordinal, parsed or not — the ordinal only
        // matters to a graph that is kept (the incremental analysis), never to this answer.
        BranchGraph graph;
        uint64_t ordinal = 0;
        size_t start = 0;
        for (size_t i = 0; i <= transcriptText.size(); ++i)
        {
            if (i < transcriptText.size() && transcriptText[i] != L'\n')
            {
                continue;
            }
            std::wstring_view line = transcriptText.substr(start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            const uint64_t lineOrdinal = ordinal++;
            const auto parsed = json::Parse(line);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                continue;
            }
            graph.FeedLine(*parsed, lineOrdinal);
        }
        return graph.ActiveUuids();
    }

    std::vector<TranscriptLineFacts> ClassifyTranscriptLines(std::wstring_view transcriptText, size_t maxUserTextChars, size_t maxAgentTextChars, bool markActiveBranch)
    {
        // The active-branch set comes from the WHOLE text (the trailing leaf marker + the full
        // uuid->parent map). markActiveBranch=false (a partial / HEAD read, whose tail marker is absent
        // and whose in-window markers would be STALE) => empty set => every message stays active.
        const std::unordered_set<std::wstring> active = markActiveBranch ? ActiveBranchUuids(transcriptText) : std::unordered_set<std::wstring>{};
        std::vector<TranscriptLineFacts> out;
        size_t start = 0;
        for (size_t i = 0; i <= transcriptText.size(); ++i)
        {
            if (i < transcriptText.size() && transcriptText[i] != L'\n')
            {
                continue;
            }
            std::wstring_view line = transcriptText.substr(start, i - start);
            start = i + 1;
            while (!line.empty() && line.back() == L'\r')
            {
                line.remove_suffix(1);
            }
            if (line.empty())
            {
                continue;
            }
            TranscriptLineFacts f = ClassifyTranscriptLine(line, maxUserTextChars, maxAgentTextChars);
            // A uuid-bearing node absent from the active set sits on a rewound-away branch. uuid-less
            // state/marker lines, and the keep-all case (empty set), stay onActiveBranch==true.
            if (!active.empty() && !f.uuid.empty() && active.count(f.uuid) == 0)
            {
                f.onActiveBranch = false;
            }
            out.push_back(std::move(f));
        }
        return out;
    }

    // ===== streaming scan + stats ============================================================

    int64_t ScanTranscript(const std::wstring& path, int64_t fromOffset, size_t maxUserTextChars, size_t maxAgentTextChars, const TranscriptLineSink& sink)
    {
        const HANDLE h = OpenShared(path);
        if (h == INVALID_HANDLE_VALUE)
        {
            return -1;
        }
        LARGE_INTEGER sz{};
        ::GetFileSizeEx(h, &sz);
        const int64_t size = sz.QuadPart;
        int64_t offset = std::max<int64_t>(0, fromOffset);
        if (offset >= size)
        {
            ::CloseHandle(h);
            return size; // nothing new (or the caller's cursor is past a replaced file — they re-key on size)
        }
        LARGE_INTEGER li{};
        li.QuadPart = offset;
        if (!::SetFilePointerEx(h, li, nullptr, FILE_BEGIN))
        {
            ::CloseHandle(h);
            return -1;
        }

        std::string carry;
        for (;;)
        {
            std::string chunk(kScanChunkBytes, '\0');
            DWORD got = 0;
            if (!::ReadFile(h, chunk.data(), static_cast<DWORD>(chunk.size()), &got, nullptr) || got == 0)
            {
                break;
            }
            chunk.resize(got);
            carry += chunk;

            const size_t consumed = ForEachLine(carry, false, [&](std::string_view lineBytes) {
                const std::wstring wide = Utf8ToWide(lineBytes.data(), lineBytes.size());
                if (!wide.empty() && sink)
                {
                    sink(ClassifyTranscriptLine(wide, maxUserTextChars, maxAgentTextChars));
                }
            });
            if (consumed > 0)
            {
                offset += static_cast<int64_t>(consumed);
                carry.erase(0, consumed);
            }
            else if (carry.size() > kForceConsumeBytes)
            {
                // A pathological unterminated run: skip it rather than carrying it forever.
                offset += static_cast<int64_t>(carry.size());
                carry.clear();
            }
        }
        ::CloseHandle(h);
        return offset; // a trailing partial line (an append in flight) stays unconsumed
    }

    bool AccumulateTranscriptStats(const std::wstring& path, TranscriptStats& stats)
    {
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) || (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            stats.found = false; // swept/vanished mid-listing — the caller drops the row
            return false;
        }
        const int64_t size = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | static_cast<int64_t>(fad.nFileSizeLow);
        if (size < stats.parsedBytes)
        {
            stats = {}; // shrank => replaced wholesale => rebuild from 0 (append-only never shrinks)
        }
        if (size == stats.parsedBytes)
        {
            stats.found = true;
            return true; // up to date — the (size,mtime)-keyed fast path
        }

        const int64_t newOffset = ScanTranscript(path, stats.parsedBytes, 2048 /*first-prompt budget*/, 0 /*no agent text for stats*/, [&stats](const TranscriptLineFacts& f) {
            if (f.timestampMs != 0 && stats.firstTimestampMs == 0)
            {
                stats.firstTimestampMs = f.timestampMs;
            }
            if (!f.sidechain && f.timestampMs != 0 &&
                (f.kind == TranscriptLineKind::UserPrompt || f.kind == TranscriptLineKind::UserToolResult || f.kind == TranscriptLineKind::Assistant))
            {
                stats.lastTimestampMs = std::max(stats.lastTimestampMs, f.timestampMs); // max, not last-seen: a fork's copied tail carries OLD stamps
            }
            if (f.kind == TranscriptLineKind::UserPrompt && !f.meta && !f.sidechain && !f.userText.empty())
            {
                ++stats.userPrompts;
                if (stats.firstUserPrompt.empty())
                {
                    stats.firstUserPrompt = FirstLineTrim(f.userText);
                }
            }
            if (f.kind == TranscriptLineKind::Assistant && !f.sidechain)
            {
                ++stats.assistantLines;
                stats.toolUses += f.toolUses;
                // Context occupancy: the NEWEST assistant usage wins. The forward scan means the
                // last assistant line with a usage block survives — i.e. the current context size.
                // A usage-less line (oldest strata) leaves the prior value intact. (Subagent lines
                // are sidechain-filtered above, so this never jumps to a subagent's context.)
                if (f.contextTokens > 0)
                {
                    stats.contextTokens = f.contextTokens;
                }
            }
            // Agentmaster (HOOKS.md "Compaction"): a compact_boundary resets the context to its postTokens
            // (ClassifyTranscriptLine puts it on the System line). Same forward, last-wins fold as the
            // assistant usage above, so file order decides: a boundary after the last assistant line wins
            // (the conversation IS that small now), an assistant line after the boundary wins over it.
            if (f.kind == TranscriptLineKind::System && !f.sidechain && f.contextTokens > 0)
            {
                stats.contextTokens = f.contextTokens;
            }
            // Deduped union of tool-touched paths (case-insensitive — Windows paths), capped.
            for (const auto& p : f.toolPaths)
            {
                if (stats.pathsAccessed.size() >= kMaxPathsAccessed)
                {
                    break;
                }
                bool seen = false;
                for (const auto& have : stats.pathsAccessed)
                {
                    if (have.size() == p.size() && ::_wcsicmp(have.c_str(), p.c_str()) == 0)
                    {
                        seen = true;
                        break;
                    }
                }
                if (!seen)
                {
                    stats.pathsAccessed.push_back(p);
                }
            }
            if (!f.title.empty())
            {
                switch (f.kind)
                {
                case TranscriptLineKind::CustomTitle:
                    stats.customTitle = f.title; // the LAST one wins (a retitle appends)
                    break;
                case TranscriptLineKind::AiTitle:
                    stats.aiTitle = f.title;
                    break;
                case TranscriptLineKind::Summary:
                    stats.summary = f.title;
                    break;
                default:
                    break;
                }
            }
            if (stats.forkedFromId.empty() && !f.forkedFromId.empty())
            {
                stats.forkedFromId = f.forkedFromId;
            }
            if (stats.cwd.empty() && !f.cwd.empty())
            {
                stats.cwd = f.cwd;
            }
            if (stats.gitBranch.empty() && !f.gitBranch.empty())
            {
                stats.gitBranch = f.gitBranch;
            }
        });
        if (newOffset < 0)
        {
            stats.found = false;
            return false;
        }
        stats.parsedBytes = newOffset;
        stats.found = true;
        return true;
    }

    // ===== absolute-path mining from free text (tool commands) ===============================

    std::vector<std::wstring> ExtractPathsFromText(std::wstring_view text, size_t maxPaths)
    {
        std::vector<std::wstring> out;
        std::unordered_set<std::wstring> seen; // case-folded, separator-normalized dedupe keys
        const auto isSep = [](wchar_t c) { return c == L'\\' || c == L'/'; };
        const auto isAlpha = [](wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); };
        const auto isAlnum = [isAlpha](wchar_t c) { return isAlpha(c) || (c >= L'0' && c <= L'9'); };
        // Characters that TERMINATE an unquoted path: illegal-in-a-name (`"<>|*?` + controls) plus
        // the prose/shell punctuation far likelier to delimit than to be part of a folder name
        // (`,;=&` + quotes). `(`/`)`/`[`/`]` are deliberately ALLOWED — "(x86)" — an UNBALANCED
        // trailing closer is trimmed after the fact. `:` terminates past the drive colon (handled
        // in the loop, so "K:\a\f.cs:12" line refs stop clean). Space has its own rule below.
        const auto isTerm = [](wchar_t c) {
            return c == L'"' || c == L'\'' || c == L'<' || c == L'>' || c == L'|' || c == L'*' || c == L'?' ||
                   c == L',' || c == L';' || c == L'=' || c == L'&' || c < 0x20;
        };
        constexpr size_t kMaxPathLen = 512; // matches the toolPaths per-path filter

        size_t i = 0;
        const size_t n = text.size();
        while (i < n && out.size() < maxPaths)
        {
            // --- find a start — a drive spec "X:\"/"X:/" or a UNC "\\server…" — at a word boundary
            // (never mid-token: "ABCK:\x" must not match at 'K'; a longer path's middle must not
            // re-match after its own separators).
            size_t start = std::wstring_view::npos;
            bool unc = false;
            if (i + 2 < n && isAlpha(text[i]) && text[i + 1] == L':' && isSep(text[i + 2]) &&
                (i == 0 || !isAlnum(text[i - 1])))
            {
                start = i;
            }
            else if (i + 3 < n && text[i] == L'\\' && text[i + 1] == L'\\' && isAlnum(text[i + 2]) &&
                     (i == 0 || (!isAlnum(text[i - 1]) && !isSep(text[i - 1]))))
            {
                start = i;
                unc = true;
            }
            if (start == std::wstring_view::npos)
            {
                ++i;
                continue;
            }
            // A path opened by a quote is consumed to its CLOSING quote — the delimiters make interior
            // spaces unambiguous (leaf spaces included), which is how "C:\Program Files (x86)\…" (TWO
            // spaces in one folder name — past the unquoted 1-space rule) is fully supported: quote it,
            // exactly as the shell itself requires for such a command to work at all.
            const wchar_t quote = (start > 0 && (text[start - 1] == L'"' || text[start - 1] == L'\'')) ? text[start - 1] : L'\0';

            // --- consume ---
            size_t j = start;
            if (quote != L'\0')
            {
                while (j < n && (j - start) < kMaxPathLen)
                {
                    const wchar_t c = text[j];
                    if (c == quote || c == L'<' || c == L'>' || c == L'|' || c == L'*' || c == L'?' || c < 0x20)
                    {
                        break;
                    }
                    ++j;
                }
            }
            else
            {
                while (j < n && (j - start) < kMaxPathLen)
                {
                    const wchar_t c = text[j];
                    if (c == L':')
                    {
                        if (j == start + 1)
                        {
                            ++j; // the drive's own colon
                            continue;
                        }
                        break; // any later colon — a "file.cs:123" line ref, a URL, prose
                    }
                    if (c == L' ')
                    {
                        // The "1 whitespace in folder names" rule: accept a SINGLE interior space
                        // only when a later separator CONFIRMS the segment continues into a deeper
                        // path ("C:\Program Files\App\x.exe" — the space sits in a folder name). A
                        // second space, a terminator, or end-of-text before any separator means the
                        // path ended AT the space: prose after a path ("cat K:\a\x.txt and then…")
                        // is never swallowed, and an unquoted leaf-with-space truncates at the space
                        // (its PARENT — what the inference votes with — stays exact; quote the path
                        // for a space-carrying leaf).
                        size_t k = j + 1;
                        bool confirmed = false;
                        while (k < n)
                        {
                            const wchar_t lc = text[k];
                            if (isSep(lc))
                            {
                                confirmed = true;
                                break;
                            }
                            if (lc == L' ' || lc == L':' || isTerm(lc))
                            {
                                break;
                            }
                            ++k;
                        }
                        if (!confirmed)
                        {
                            break;
                        }
                        ++j;
                        continue;
                    }
                    if (isTerm(c))
                    {
                        break;
                    }
                    ++j;
                }
            }

            std::wstring token{ text.substr(start, j - start) };

            // --- tail trim: sentence punctuation, an UNBALANCED closer, trailing separators ---
            bool trimmedSomething = true;
            while (trimmedSomething && !token.empty())
            {
                trimmedSomething = false;
                const wchar_t b = token.back();
                if (b == L' ' || b == L'.' || b == L'!')
                {
                    token.pop_back(); // a folder/file can't END in '.' on Windows; ' '/'!' are sentence context
                    trimmedSomething = true;
                }
                else if ((b == L')' && token.find(L'(') == std::wstring::npos) ||
                         (b == L']' && token.find(L'[') == std::wstring::npos))
                {
                    token.pop_back(); // "(K:\repo\src)" — the closer belongs to the prose, "(x86)" keeps its pair
                    trimmedSomething = true;
                }
            }
            while (!token.empty() && isSep(token.back()))
            {
                token.pop_back();
            }

            // --- validate: at least one child segment below the root (a bare "K:\" / "\\s\share"
            // carries no signal for either consumer) ---
            bool valid = false;
            if (!unc)
            {
                valid = token.size() >= 4 && isSep(token[2]); // "K:\a" at minimum
            }
            else
            {
                const size_t serverSep = token.find_first_of(L"\\/", 2);
                const size_t shareSep = (serverSep == std::wstring::npos) ? std::wstring::npos : token.find_first_of(L"\\/", serverSep + 1);
                valid = shareSep != std::wstring::npos && shareSep + 1 < token.size(); // "\\server\share\x" at minimum
            }
            if (valid)
            {
                std::wstring key = token;
                for (auto& c : key)
                {
                    if (c >= L'A' && c <= L'Z')
                    {
                        c = static_cast<wchar_t>(c - L'A' + L'a');
                    }
                    else if (c == L'/')
                    {
                        c = L'\\';
                    }
                }
                if (seen.insert(std::move(key)).second)
                {
                    out.push_back(std::move(token));
                }
            }
            i = (j > start) ? j : start + 1; // resume past the match (or past a degenerate start)
        }
        return out;
    }

    // ===== inferred working directory (tab color modes) ======================================

    std::wstring InferWorkingDirectory(const std::vector<std::wstring>& paths,
                                       const std::wstring& fallbackDir,
                                       const std::function<std::wstring(const std::wstring&)>& gitRootOf)
    {
        // THE RANKING ("ranked and picked by the most reoccurring occurrence"). Every tool-touched
        // path votes for its whole ancestor DIRECTORY chain (the leaf itself is excluded: tool
        // paths are mostly files, and a searched-dir input just votes one level shallower);
        // candidates begin ONE SEGMENT BELOW the path's root token — a drive root ("K:") or a UNC
        // share root ("\\server\share") can never win. Each voting path then belongs to exactly
        // one WORK CLUSTER — its enclosing git root (the `gitRootOf` arm) or, outside any repo,
        // its top-level directory below the root token — and the clusters are RANKED by how many
        // paths they hold: the STRICT top cluster wins (a tie for the top has no single "most
        // common" answer -> fallbackDir). A GIT cluster answers its repo root AS-IS (never
        // deeper — the repo is one working area); a non-git cluster answers by LOCAL-MAJORITY
        // DESCENT from its top dir — step into a child only while that child holds the strict
        // majority (>50%) of ITS PARENT's paths — which is what prioritizes between a path and
        // its BASES by occurrence: the base keeps the pick unless one child genuinely
        // concentrates it (so a stray one-off read can never drag the pick toward the drive
        // root, and a 60/40 sibling split stays on the shared base). See the header doc.
        struct DirVote
        {
            int count{};
            size_t depth{}; // segments below the root token (1 == "K:\source")
            std::wstring spelling; // first-seen original spelling (the returned form)
        };
        // A work cluster: the disjoint per-path grouping the ranking runs over.
        struct Cluster
        {
            int count{};
            bool git{}; // true == `spelling` is a git ROOT (answered as-is); false == descend from it
            std::wstring spelling; // the git root, or the top-level dir (== that votes[] spelling)
        };
        std::unordered_map<std::wstring, DirVote> votes; // keyed by NormDirKey (Rule #8)
        std::unordered_map<std::wstring, Cluster> clusters; // keyed by NormDirKey of the cluster anchor
        int total = 0; // paths that cast at least one vote
        constexpr size_t kMaxSegmentsPerPath = 64; // sanity bound; real paths are far shallower

        for (const auto& raw : paths)
        {
            if (raw.empty())
            {
                continue;
            }
            // Separator-normalize a copy (keep the original case — the SPELLING we return); strip
            // trailing separators so a dir input and its file sibling agree on segmentation.
            std::wstring p = raw;
            for (auto& ch : p)
            {
                if (ch == L'/')
                {
                    ch = L'\\';
                }
            }
            while (!p.empty() && p.back() == L'\\')
            {
                p.pop_back();
            }
            // The root token: everything candidates must reach BELOW — a UNC share root
            // ("\\server\share") or a drive root ("K:"). A path with NEITHER (a relative tool
            // path like "src\cascadia", or a POSIX-absolute one) casts no vote: its prefixes
            // aren't real directory keys here, and a relative-token majority must never become
            // the inferred dir.
            size_t rootEnd = 0;
            if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\')
            {
                const size_t serverSep = p.find(L'\\', 2); // after "\\server"
                const size_t shareSep = (serverSep == std::wstring::npos) ? std::wstring::npos : p.find(L'\\', serverSep + 1);
                if (shareSep == std::wstring::npos)
                {
                    continue; // just "\\server" or "\\server\share" — no parent chain below the root
                }
                rootEnd = shareSep; // the share root "\\server\share"
            }
            else if (p.size() >= 2 && p[1] == L':')
            {
                rootEnd = 2; // the drive root "K:"
            }
            else
            {
                continue; // relative / rootless — never a vote
            }
            // Collect the separator positions PAST the root token; each separator terminates one
            // ancestor prefix (the segment run before it). The LEAF (past the last separator) is
            // deliberately not a candidate.
            bool voted = false;
            size_t depth = 0;
            std::wstring firstPrefix; // the depth-1 dir — the NON-git cluster anchor
            std::wstring parentDir; // the DEEPEST prefix == the path's parent dir (the git-arm probe point)
            for (size_t i = rootEnd; i < p.size() && depth < kMaxSegmentsPerPath; ++i)
            {
                if (p[i] != L'\\')
                {
                    continue;
                }
                if (i == rootEnd)
                {
                    continue; // the separator right after the root ("K:\") delimits no candidate yet
                }
                ++depth; // "K:\source\Agentmaster\f.cs": sep after "source" -> depth 1, after "Agentmaster" -> 2
                const std::wstring prefix = p.substr(0, i);
                const std::wstring key = NormDirKey(prefix);
                auto& v = votes[key];
                if (v.count == 0)
                {
                    v.depth = depth;
                    v.spelling = prefix;
                }
                ++v.count;
                voted = true;
                if (depth == 1)
                {
                    firstPrefix = prefix;
                }
                parentDir = prefix;
            }
            if (!voted)
            {
                continue;
            }
            ++total;
            // Cluster assignment. Git arm: this path's parent dir -> its enclosing git root
            // (empty = not in a repo); nested repos land on the NEAREST root, so per-cluster
            // tallies stay disjoint. A bare drive/share-root result is ignored (a root can never
            // win) — such a path clusters by its top-level dir like any non-repo path.
            std::wstring clusterKey;
            std::wstring clusterSpelling;
            bool clusterGit = false;
            if (gitRootOf)
            {
                std::wstring root = gitRootOf(parentDir);
                for (auto& ch : root)
                {
                    if (ch == L'/')
                    {
                        ch = L'\\';
                    }
                }
                while (!root.empty() && root.back() == L'\\')
                {
                    root.pop_back();
                }
                bool belowRoot = false; // >=1 segment below the root token (same bar as the vote candidates)
                if (root.size() >= 2 && root[0] == L'\\' && root[1] == L'\\')
                {
                    const size_t serverSep = root.find(L'\\', 2);
                    const size_t shareSep = (serverSep == std::wstring::npos) ? std::wstring::npos : root.find(L'\\', serverSep + 1);
                    belowRoot = shareSep != std::wstring::npos && shareSep + 1 < root.size();
                }
                else if (root.size() >= 4 && root[1] == L':' && root[2] == L'\\')
                {
                    belowRoot = true; // "K:\a" at minimum
                }
                if (belowRoot)
                {
                    clusterKey = NormDirKey(root);
                    clusterSpelling = std::move(root);
                    clusterGit = true;
                }
            }
            if (clusterKey.empty())
            {
                clusterKey = NormDirKey(firstPrefix);
                clusterSpelling = firstPrefix;
            }
            auto& cl = clusters[clusterKey];
            if (cl.count == 0)
            {
                cl.git = clusterGit;
                cl.spelling = std::move(clusterSpelling);
            }
            ++cl.count;
        }
        if (total == 0)
        {
            return fallbackDir; // nothing usable touched yet
        }
        // RANK the clusters by occurrences — the strict top wins. A tied top (a 50/50 split across
        // two repos or two drives) has no single "most reoccurring" cluster -> the launch cwd.
        const Cluster* top = nullptr;
        int secondCount = 0;
        for (const auto& kv : clusters)
        {
            if (!top || kv.second.count > top->count)
            {
                secondCount = top ? top->count : 0;
                top = &kv.second;
            }
            else if (kv.second.count > secondCount)
            {
                secondCount = kv.second.count;
            }
        }
        if (!top || top->count <= secondCount)
        {
            return fallbackDir; // tied top rank
        }
        if (top->git)
        {
            return top->spelling; // the repo root, as-is (never a subfolder of it)
        }
        // Local-majority descent inside the winning cluster: from its top dir, step into the child
        // holding the strict majority of the CURRENT dir's paths; stop where no child does — that
        // base then IS the answer. Sibling counts are disjoint (each path passes through exactly
        // one child), so a majority child is necessarily the unique maximum: tied children can
        // never clear the bar, and the base keeps the pick.
        std::wstring curKey = NormDirKey(top->spelling);
        const auto curIt = votes.find(curKey);
        if (curIt == votes.end())
        {
            return fallbackDir; // structurally unreachable (every clustered path voted its depth-1 dir)
        }
        const DirVote* cur = &curIt->second;
        for (;;)
        {
            const DirVote* bestChild = nullptr;
            const std::wstring* bestChildKey = nullptr;
            for (const auto& [key, v] : votes)
            {
                if (v.depth != cur->depth + 1 ||
                    key.size() <= curKey.size() ||
                    key[curKey.size()] != L'\\' ||
                    key.compare(0, curKey.size(), curKey) != 0)
                {
                    continue; // not a direct child of the current dir
                }
                if (!bestChild || v.count > bestChild->count ||
                    (v.count == bestChild->count && key < *bestChildKey)) // determinism only — a tie can never descend
                {
                    bestChild = &v;
                    bestChildKey = &key;
                }
            }
            if (!bestChild || bestChild->count * 2 <= cur->count)
            {
                break; // no child concentrates a majority of this base's paths — the base wins
            }
            cur = bestChild;
            curKey = *bestChildKey;
        }
        return cur->spelling;
    }

    std::wstring FindGitRootForDir(const std::wstring& dir)
    {
        // Walk UP from `dir` probing each ancestor for a `.git` entry — a DIRECTORY (normal
        // checkout) or a FILE (worktree / submodule: `.claude\worktrees\<x>\.git` is a file
        // pointing at the main repo's gitdir — for our purpose the worktree IS the root: it's a
        // distinct working area, and the NEAREST `.git` wins so worktree work never keys the
        // outer checkout). GetFileAttributesW catches both forms in one probe. Deliberately
        // stops ABOVE the drive/UNC-share root: a root-level repo could never win the inference
        // vote (roots never win, InferWorkingDirectory's contract), so probing it would only
        // cost IO to produce an ignored answer.
        std::wstring p = dir;
        for (auto& ch : p)
        {
            if (ch == L'/')
            {
                ch = L'\\';
            }
        }
        while (!p.empty() && p.back() == L'\\')
        {
            p.pop_back();
        }
        size_t rootEnd = 0; // end of the root token ("K:" or "\\server\share") — never probed
        if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\')
        {
            const size_t serverSep = p.find(L'\\', 2);
            const size_t shareSep = (serverSep == std::wstring::npos) ? std::wstring::npos : p.find(L'\\', serverSep + 1);
            if (shareSep == std::wstring::npos)
            {
                return {}; // just "\\server" / "\\server\share" — nothing below a root to probe
            }
            rootEnd = shareSep;
        }
        else if (p.size() >= 2 && p[1] == L':')
        {
            rootEnd = 2;
        }
        else
        {
            return {}; // relative / rootless — no anchored ancestor chain
        }
        while (p.size() > rootEnd + 1) // strictly below the root token
        {
            if (::GetFileAttributesW((p + L"\\.git").c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                return p; // nearest enclosing repo (dir or worktree/submodule file)
            }
            const size_t lastSep = p.find_last_of(L'\\');
            if (lastSep == std::wstring::npos || lastSep <= rootEnd)
            {
                break; // next cut would be the root itself
            }
            p.resize(lastSep);
        }
        return {};
    }

    void ExcludePathsUnderRoots(std::vector<std::wstring>& paths, const std::vector<std::wstring>& roots)
    {
        if (paths.empty() || roots.empty())
        {
            return;
        }
        // Fold once (lowercase + backslash + no trailing sep) — the same normalization NormDirKey
        // applies, done locally so a root and a path fold identically.
        const auto fold = [](const std::wstring& s) {
            std::wstring f = s;
            for (auto& c : f)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
                else if (c == L'/')
                {
                    c = L'\\';
                }
            }
            while (!f.empty() && f.back() == L'\\')
            {
                f.pop_back();
            }
            return f;
        };
        std::vector<std::wstring> foldedRoots;
        foldedRoots.reserve(roots.size());
        for (const auto& r : roots)
        {
            if (std::wstring fr = fold(r); !fr.empty())
            {
                foldedRoots.push_back(std::move(fr));
            }
        }
        if (foldedRoots.empty())
        {
            return;
        }
        paths.erase(std::remove_if(paths.begin(), paths.end(), [&](const std::wstring& raw) {
                        const std::wstring p = fold(raw);
                        for (const auto& r : foldedRoots)
                        {
                            // Segment-boundary containment: the root itself, or root + '\' + more —
                            // "c:\temp" must never swallow "c:\temperature\x".
                            if (p.size() == r.size() ? p == r :
                                                       (p.size() > r.size() && p[r.size()] == L'\\' && p.compare(0, r.size(), r) == 0))
                            {
                                return true;
                            }
                        }
                        return false;
                    }),
                    paths.end());
    }

    std::vector<std::wstring> CollectMachineTempRoots()
    {
        std::vector<std::wstring> out;
        wchar_t tmp[MAX_PATH + 2]{};
        if (const DWORD n = ::GetTempPathW(MAX_PATH + 1, tmp); n > 0 && n <= MAX_PATH + 1)
        {
            std::wstring t{ tmp, n };
            // An 8.3 spelling ("RUNNER~1") would defeat the prefix match against the long-form
            // paths transcripts carry — long-form it (best-effort; on failure keep the original).
            wchar_t longForm[1024]{};
            if (const DWORD ln = ::GetLongPathNameW(t.c_str(), longForm, 1024); ln > 0 && ln < 1024)
            {
                t.assign(longForm, ln);
            }
            out.push_back(std::move(t));
        }
        wchar_t win[MAX_PATH + 1]{};
        if (const UINT wn = ::GetWindowsDirectoryW(win, MAX_PATH); wn > 0 && wn <= MAX_PATH)
        {
            out.push_back(std::wstring{ win, wn } + L"\\Temp"); // services/system-context scratch
        }
        return out;
    }

    // ===== cheap row facts (head + growing tail) =============================================

    TranscriptQuickFacts ReadTranscriptQuickFacts(const std::wstring& path, int64_t fileBirthMs)
    {
        TranscriptQuickFacts q;
        const HANDLE h = OpenShared(path);
        if (h == INVALID_HANDLE_VALUE)
        {
            return q;
        }
        q.found = true;
        LARGE_INTEGER sz{};
        ::GetFileSizeEx(h, &sz);
        const int64_t size = sz.QuadPart;

        // HEAD: first timestamped line (created) + cwd + fork stamp. The prefix is tiny state
        // lines, but a giant first file-history-snapshot can overflow a window — grow the ladder
        // until a timestamp lands (or the cap).
        int64_t firstTs = 0;
        for (const int64_t w : kWindowLadder)
        {
            const int64_t want = std::min<int64_t>(w, size);
            const std::string bytes = ReadAt(h, 0, static_cast<size_t>(want));
            const bool wholeFile = want >= size;
            firstTs = 0; // re-derive over the (re-read) wider window
            ForEachLine(bytes, wholeFile, [&](std::string_view lineBytes) {
                if (firstTs != 0 && q.fork && !q.cwd.empty())
                {
                    return; // everything harvested
                }
                const std::wstring wide = Utf8ToWide(lineBytes.data(), lineBytes.size());
                const auto f = ClassifyTranscriptLine(wide, 0, 0);
                if (f.timestampMs != 0 && firstTs == 0)
                {
                    firstTs = f.timestampMs;
                }
                if (!f.forkedFromId.empty() && !q.fork)
                {
                    q.fork = true;
                    q.forkedFromId = f.forkedFromId;
                }
                if (q.cwd.empty() && !f.cwd.empty())
                {
                    q.cwd = f.cwd;
                }
            });
            if (firstTs != 0 || wholeFile)
            {
                break;
            }
        }

        // TAIL: the last non-sidechain user/assistant timestamp == the real last activity. The
        // literal tail is usually untimestamped state lines (and single lines exceed 1 MiB), so
        // grow the window until a message lands or the cap is hit.
        for (const int64_t w : kWindowLadder)
        {
            const int64_t want = std::min<int64_t>(w, size);
            const int64_t at = size - want;
            std::string bytes = ReadAt(h, at, static_cast<size_t>(want));
            size_t begin = 0;
            if (at > 0)
            {
                const size_t nl = bytes.find('\n');
                if (nl == std::string::npos)
                {
                    continue; // one giant partial line — widen
                }
                begin = nl + 1; // drop the partial first segment
            }
            int64_t last = 0;
            ForEachLine(std::string_view{ bytes }.substr(begin), true, [&](std::string_view lineBytes) {
                const std::wstring wide = Utf8ToWide(lineBytes.data(), lineBytes.size());
                const auto f = ClassifyTranscriptLine(wide, 0, 0);
                if (!f.sidechain && f.timestampMs != 0 &&
                    (f.kind == TranscriptLineKind::UserPrompt || f.kind == TranscriptLineKind::UserToolResult || f.kind == TranscriptLineKind::Assistant))
                {
                    last = std::max(last, f.timestampMs);
                }
            });
            if (last != 0 || want >= size)
            {
                q.lastActivityMs = last;
                break;
            }
        }

        // CREATION TIME (resume-hardened). Claude REWRITES the whole transcript on `--resume`, which
        // resets the file's creation time (ctime/birth) to "now" — verified live: a session whose
        // messages are all from day 1 reports a birth that marches forward on every resume. So
        // fileBirthMs is unreliable: it can land AFTER the session's own newest message. A session
        // cannot be born after its last activity, so clamp a "future" birth back to the last real
        // activity. This keeps a resumed session's created time STABLE instead of drifting forward each
        // resume — which otherwise corrupts created-time sort/display and can spoof a continuation edge
        // (an old session made to look freshly created lands inside a later session's gap window).
        // Healthy transcripts (birth <= lastActivity) are unaffected; this is a no-op for them.
        int64_t birthMs = fileBirthMs;
        if (q.lastActivityMs > 0 && birthMs > q.lastActivityMs)
        {
            birthMs = q.lastActivityMs;
        }
        // A fork's copied line timestamps predate the file (they're the parent's verbatim), so its true
        // creation is the file birth (clamped above). A normal session's first timestamped line IS its
        // creation; a prefix-only (never-prompted) file keeps firstTs==0 so the CALLER falls back to
        // birth/mtime (the established contract — do not fill it in here).
        q.createdMs = q.fork ? birthMs : firstTs;

        ::CloseHandle(h);
        return q;
    }

    // ===== live-session presence =============================================================

    int64_t PresenceProcStartToUnixMs(std::wstring_view procStart) noexcept
    {
        // A FILETIME is a 64-bit tick count; accept ONLY a plain run of 1..20 decimal digits and reject
        // anything that would overflow uint64 — a malformed value must read "unknown" (0), never a
        // wrapped number that could reject the correct row.
        if (procStart.empty() || procStart.size() > 20)
        {
            return 0;
        }
        uint64_t ticks = 0;
        for (const wchar_t c : procStart)
        {
            if (c < L'0' || c > L'9')
            {
                return 0;
            }
            const uint64_t digit = static_cast<uint64_t>(c - L'0');
            if (ticks > (UINT64_MAX - digit) / 10ULL)
            {
                return 0; // overflow
            }
            ticks = ticks * 10ULL + digit;
        }
        // Same arithmetic as FileTimeToUnixMs (1601 -> 1970 offset, then truncate to ms), so a row
        // written by the process compares EQUAL to ProcessStartUnixMs of that process.
        constexpr uint64_t kEpochDiff = 116444736000000000ULL;
        if (ticks < kEpochDiff)
        {
            return 0;
        }
        return static_cast<int64_t>((ticks - kEpochDiff) / 10000ULL);
    }

    bool PresenceRowMatchesProcess(const SessionPresenceRow& r, int64_t procStartUnixMs) noexcept
    {
        if (procStartUnixMs <= 0)
        {
            return true; // unknown process start: nothing to compare (the pid is already a live claude)
        }
        if (r.procStartUnixMs > 0)
        {
            // The exact identity: both sides are the SAME FILETIME truncated the same way. A mismatch
            // is a different process that reused the pid — reject even if startedAt happens to fit.
            const int64_t d = r.procStartUnixMs - procStartUnixMs;
            return d >= -kPresenceProcStartToleranceMs && d <= kPresenceProcStartToleranceMs;
        }
        // Legacy rows (no procStart): claude stamps startedAt shortly AFTER its process is created.
        return r.startedAtMs >= procStartUnixMs - kPresenceStartedAtEarlySkewMs &&
               r.startedAtMs <= procStartUnixMs + kPresenceStartedAtLateSkewMs;
    }

    namespace
    {
        // Parse ONE presence file into `r` (the body every presence reader shares — ReadSessionPresenceIn's loop
        // and the by-pid reader). Returns true for a JSON object with a pid and a sessionId.
        //   path — the `<pid>.json` file.
        //   r    — receives the row.
        // Throws std::bad_alloc only.
        bool ParsePresenceFile(const std::wstring& path, SessionPresenceRow& r)
        {
            const std::string bytes = ReadFileWhole(path, 64 << 10);
            if (bytes.empty())
            {
                return false;
            }
            const std::wstring wide = Utf8ToWide(bytes.data(), bytes.size());
            const auto parsed = json::Parse(wide);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return false;
            }
            r.pid = parsed->U32At(L"pid");
            r.sessionId = parsed->StrAt(L"sessionId");
            r.cwd = parsed->StrAt(L"cwd");
            r.status = parsed->StrAt(L"status");
            r.version = parsed->StrAt(L"version");
            r.startedAtMs = parsed->I64At(L"startedAt");
            r.updatedAtMs = parsed->I64At(L"updatedAt");
            // Agentmaster: the blocked-on-user detail + the transition instant (see the header).
            // Both absent on older claude builds -> "" / 0, which every consumer treats as
            // "no such signal" and falls back to the transcript/hook belts.
            r.waitingFor = parsed->StrAt(L"waitingFor");
            r.statusUpdatedAtMs = parsed->I64At(L"statusUpdatedAt");
            // Agentmaster: the exact process-creation stamp (see the header) — a decimal STRING,
            // because a FILETIME (~1.3e17) is far past a double's 2^53 exact range; json::Value would
            // round a numeric form, so only the string is decoded (a numeric one reads 0 = unknown,
            // which falls back to the startedAt window rather than risking a false reject).
            r.procStartUnixMs = PresenceProcStartToUnixMs(parsed->StrAt(L"procStart"));
            // Agentmaster (OBSERVER.md §21): the background-session facts (see the header). Absent on an older claude -> "" /
            // false, which reads as an ordinary interactive session everywhere.
            r.kind = parsed->StrAt(L"kind");
            r.jobId = parsed->StrAt(L"jobId");
            r.parkedJobId = parsed->StrAt(L"parkedJobId");
            r.name = parsed->StrAt(L"name");
            r.spare = parsed->BoolAt(L"spare");
            return r.pid != 0 && !r.sessionId.empty();
        }

        // The live presence directory: `<claude home>\sessions`, the sibling of `<claude home>\projects`.
        // Returns "" when the claude home cannot be resolved.
        std::wstring LivePresenceDir()
        {
            std::wstring projects = ClaudeProjectsDir();
            while (!projects.empty() && (projects.back() == L'\\' || projects.back() == L'/'))
            {
                projects.pop_back();
            }
            const size_t cut = projects.find_last_of(L"\\/");
            if (cut == std::wstring::npos)
            {
                return {};
            }
            return projects.substr(0, cut) + L"\\sessions";
        }
    }

    std::vector<SessionPresenceRow> ReadSessionPresenceIn(std::wstring_view sessionsDir)
    {
        std::vector<SessionPresenceRow> out;
        if (sessionsDir.empty())
        {
            return out;
        }
        const std::wstring root{ sessionsDir };
        WIN32_FIND_DATAW fd{};
        const HANDLE h = ::FindFirstFileW((root + L"\\*.json").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
        {
            return out;
        }
        do
        {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            {
                continue;
            }
            SessionPresenceRow r;
            if (ParsePresenceFile(root + L"\\" + fd.cFileName, r))
            {
                out.push_back(std::move(r));
            }
        } while (::FindNextFileW(h, &fd));
        ::FindClose(h);
        return out;
    }

    bool ReadSessionPresenceForPidIn(std::wstring_view sessionsDir, uint32_t pid, SessionPresenceRow& out)
    {
        if (sessionsDir.empty() || pid == 0)
        {
            return false;
        }
        SessionPresenceRow r;
        if (!ParsePresenceFile(std::wstring{ sessionsDir } + L"\\" + std::to_wstring(pid) + L".json", r) || r.pid != pid)
        {
            return false; // missing, unparseable, or a file whose own pid disagrees with its name (never trusted)
        }
        out = std::move(r);
        return true;
    }

    bool ReadSessionPresenceForPid(uint32_t pid, SessionPresenceRow& out)
    {
        return ReadSessionPresenceForPidIn(LivePresenceDir(), pid, out);
    }

    std::vector<SessionPresenceRow> ReadSessionPresence()
    {
        // The presence dir is `<claude home>\sessions`, the sibling of `<claude home>\projects`.
        std::wstring projects = ClaudeProjectsDir();
        while (!projects.empty() && (projects.back() == L'\\' || projects.back() == L'/'))
        {
            projects.pop_back();
        }
        const size_t cut = projects.find_last_of(L"\\/");
        if (cut == std::wstring::npos)
        {
            return {};
        }
        return ReadSessionPresenceIn(projects.substr(0, cut) + L"\\sessions");
    }

    // ===== the per-session sidecar index =====================================================

    SessionIndexEntry LoadOrRefreshSessionIndexIn(const std::wstring& indexDir, const TranscriptRef& ref)
    {
        SessionIndexEntry e;
        e.sessionId = ref.sessionId;
        e.path = ref.path;
        e.birthMs = ref.birthMs;
        if (indexDir.empty() || ref.sessionId.empty())
        {
            return e;
        }
        const std::wstring sidecar = indexDir + L"\\" + ref.sessionId + L".json";

        // Load the prior sidecar (if any) — its (size, mtime) is the invalidation key, its
        // stats.parsedBytes the resume cursor.
        int64_t cachedSize = -1, cachedMtime = -1;
        int64_t cachedCtx = -1; // ctxTokens read from the sidecar; -1 == the key was ABSENT (a pre-contextTokens sidecar — see the backfill below)
        int64_t cachedCtxVer = 0; // the sidecar's `ctxv` (the ctxTokens semantics version); 0 == absent (pre-compaction-aware) — see kSidecarCtxVersion
        {
            const std::string bytes = ReadFileWhole(sidecar, 4 << 20);
            if (!bytes.empty())
            {
                const std::wstring wide = Utf8ToWide(bytes.data(), bytes.size());
                const auto parsed = json::Parse(wide);
                if (parsed && parsed->type == json::Value::Type::Obj && parsed->StrAt(L"sid") == ref.sessionId)
                {
                    const auto& o = *parsed;
                    cachedSize = o.I64At(L"size", -1);
                    cachedMtime = o.I64At(L"mtime", -1);
                    e.stats.parsedBytes = o.I64At(L"parsedBytes");
                    e.stats.firstTimestampMs = o.I64At(L"firstTs");
                    e.stats.lastTimestampMs = o.I64At(L"lastTs");
                    e.stats.userPrompts = static_cast<int>(o.I64At(L"userPrompts"));
                    e.stats.assistantLines = static_cast<int>(o.I64At(L"assistantLines"));
                    e.stats.toolUses = static_cast<int>(o.I64At(L"toolUses"));
                    e.stats.customTitle = o.StrAt(L"customTitle");
                    e.stats.aiTitle = o.StrAt(L"aiTitle");
                    e.stats.summary = o.StrAt(L"summary");
                    e.stats.firstUserPrompt = o.StrAt(L"firstUserPrompt");
                    e.stats.forkedFromId = o.StrAt(L"forkedFromId");
                    e.stats.cwd = o.StrAt(L"cwd");
                    e.stats.gitBranch = o.StrAt(L"gitBranch");
                    cachedCtx = o.I64At(L"ctxTokens", -1); // -1 == absent (an old sidecar): triggers the one-time backfill below
                    cachedCtxVer = o.I64At(L"ctxv", 0); // 0 == absent: ctxTokens predates compact-boundary awareness
                    e.stats.contextTokens = cachedCtx < 0 ? 0 : cachedCtx;
                    if (const auto* paths = o.Find(L"paths"); paths && paths->type == json::Value::Type::Arr)
                    {
                        for (const auto& p : paths->arr)
                        {
                            if (p.type == json::Value::Type::Str && e.stats.pathsAccessed.size() < kMaxPathsAccessed)
                            {
                                e.stats.pathsAccessed.push_back(p.str);
                            }
                        }
                    }
                    e.stats.found = true;
                }
            }
        }
        // One-time migration: a sidecar written BEFORE contextTokens existed lacks the `ctxTokens`
        // key (cachedCtx == -1). If the session has assistant turns there's a real context value to
        // recover, so force a single rebuild-from-0 to fill it; the rewritten sidecar then carries
        // the key (>= 0) and never re-triggers. A genuinely usage-less session writes ctxTokens=0 and
        // is a normal cache hit next time. (Same one-time full read the index already paid when first
        // built — paid once more, only for in-window sessions, only on the first open after this ships.)
        // Agentmaster (HOOKS.md "Compaction"): the same one-time rebuild also fires for a sidecar whose
        // ctxTokens was derived BEFORE compact boundaries counted (ctxv below kSidecarCtxVersion): a
        // session compacted after its last assistant line would otherwise keep showing its
        // pre-compaction size forever. Only sessions with assistant lines (a real value) pay it, once.
        const bool needsCtxBackfill = (cachedCtx < 0 || cachedCtxVer < kSidecarCtxVersion) && e.stats.assistantLines > 0;
        if (cachedSize == ref.sizeBytes && cachedMtime == ref.mtimeMs && e.stats.found && !needsCtxBackfill)
        {
            e.sizeBytes = cachedSize;
            e.mtimeMs = cachedMtime;
            e.valid = true;
            return e; // cache hit: the sidecar IS current — zero transcript IO
        }
        if (needsCtxBackfill)
        {
            e.stats = {}; // rebuild from offset 0 so contextTokens is filled (every other field recomputes identically)
        }

        // Stale / absent: resume the accumulate (only the appended suffix is read; a shrink
        // auto-rebuilds inside AccumulateTranscriptStats) and rewrite the sidecar.
        if (!AccumulateTranscriptStats(ref.path, e.stats))
        {
            e.valid = false; // transcript swept mid-listing
            return e;
        }
        e.sizeBytes = ref.sizeBytes;
        e.mtimeMs = ref.mtimeMs;
        e.valid = true;

        json::Value o = json::Value::MkObj();
        o.Set(L"sid", json::Value::MkStr(ref.sessionId));
        o.Set(L"path", json::Value::MkStr(ref.path));
        o.Set(L"size", json::Value::MkNum(static_cast<double>(ref.sizeBytes)));
        o.Set(L"mtime", json::Value::MkNum(static_cast<double>(ref.mtimeMs)));
        o.Set(L"birth", json::Value::MkNum(static_cast<double>(ref.birthMs)));
        o.Set(L"parsedBytes", json::Value::MkNum(static_cast<double>(e.stats.parsedBytes)));
        o.Set(L"firstTs", json::Value::MkNum(static_cast<double>(e.stats.firstTimestampMs)));
        o.Set(L"lastTs", json::Value::MkNum(static_cast<double>(e.stats.lastTimestampMs)));
        o.Set(L"userPrompts", json::Value::MkNum(e.stats.userPrompts));
        o.Set(L"assistantLines", json::Value::MkNum(e.stats.assistantLines));
        o.Set(L"toolUses", json::Value::MkNum(e.stats.toolUses));
        o.Set(L"ctxTokens", json::Value::MkNum(static_cast<double>(e.stats.contextTokens))); // context occupancy (≤ a few M — exact in a double)
        o.Set(L"ctxv", json::Value::MkNum(static_cast<double>(kSidecarCtxVersion))); // the ctxTokens semantics version (compact-boundary aware) — see kSidecarCtxVersion
        o.Set(L"customTitle", json::Value::MkStr(e.stats.customTitle));
        o.Set(L"aiTitle", json::Value::MkStr(e.stats.aiTitle));
        o.Set(L"summary", json::Value::MkStr(e.stats.summary));
        o.Set(L"firstUserPrompt", json::Value::MkStr(e.stats.firstUserPrompt));
        o.Set(L"forkedFromId", json::Value::MkStr(e.stats.forkedFromId));
        o.Set(L"cwd", json::Value::MkStr(e.stats.cwd));
        o.Set(L"gitBranch", json::Value::MkStr(e.stats.gitBranch));
        json::Value paths = json::Value::MkArr();
        for (const auto& p : e.stats.pathsAccessed)
        {
            paths.Push(json::Value::MkStr(p));
        }
        o.Set(L"paths", std::move(paths));
        WriteFileUtf8(sidecar, json::Dump(o));
        return e;
    }

    SessionIndexEntry LoadOrRefreshSessionIndex(const TranscriptRef& ref)
    {
        const std::wstring dir = AgentmasterStateDir() + L"\\sessions-index";
        ::CreateDirectoryW(dir.c_str(), nullptr); // idempotent; parent exists (the state dir)
        return LoadOrRefreshSessionIndexIn(dir, ref);
    }

}
