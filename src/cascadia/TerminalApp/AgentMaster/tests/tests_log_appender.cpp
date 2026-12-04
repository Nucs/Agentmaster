// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — UI_THREAD.md §20j item 5 (the logs keep their files open), LogAppender.h, on real files in a scratch
// folder:
//   1. records and stamps: whole lines stamped once each, in order; a partial line and its rest share one stamp
//      (AtLineStart); StampRule::Always stamps every record; an empty record writes nothing;
//   2. the held handle: open right after a line; a reader that shares writing (the C runtime, Python, Get-Content) reads
//      while it is held; a reader that refuses to share writing is refused while it is held (Windows' rule: the known
//      limit) and served once the idle close came; the idle close comes;
//   3. a rename and a delete of the file while lines keep coming: the timer's check notices and the next line starts the
//      file again at its path; the renamed file keeps the earlier lines;
//   4. two appenders (two modules) writing one file from two threads at once: every record lands whole (FILE_APPEND_DATA's
//      atomic appends), none lost or overwritten;
//   5. no folder / a missing folder: nothing written, nothing held, no throw; an idle time of zero never holds;
//   6. a destroyed appender closes what it held (an exclusive open succeeds after it);
//   7. the engine's AppendStateLog goes through the shared appender: the line is in hooks.log and the file is held.
// The waits poll for up to several seconds, so a loaded machine slows the test but never fails it.

#include "m5_tests.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../ClaudeSpawn.h"
#include "../LogAppender.h"

namespace
{
    /// <summary>Reads a whole file the way the C runtime's readers do (shared for writing), as bytes.</summary>
    /// <param name="path">The file.</param>
    /// <returns>Its bytes; empty when it cannot be opened.</returns>
    std::string ReadShared(const std::filesystem::path& path)
    {
        std::ifstream in{ path, std::ios::binary };
        return std::string{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
    }

    /// <summary>Splits text into its '\n'-separated lines (a last line without '\n' is kept).</summary>
    /// <param name="text">The text.</param>
    /// <returns>The lines, without their '\n'.</returns>
    std::vector<std::string> Lines(const std::string& text)
    {
        std::vector<std::string> out;
        size_t start = 0;
        while (start < text.size())
        {
            const size_t end = text.find('\n', start);
            if (end == std::string::npos)
            {
                out.push_back(text.substr(start));
                break;
            }
            out.push_back(text.substr(start, end - start));
            start = end + 1;
        }
        return out;
    }

    /// <summary>Whether <paramref name="line"/> starts with a "[HH:MM:SS.mmm] " stamp.</summary>
    /// <param name="line">One line.</param>
    /// <returns>True when the first 15 characters are a stamp.</returns>
    bool Stamped(const std::string& line)
    {
        if (line.size() < Agentmaster::LogFiles::kStampLength)
        {
            return false;
        }
        const auto digit = [&](size_t i) { return line[i] >= '0' && line[i] <= '9'; };
        return line[0] == '[' && digit(1) && digit(2) && line[3] == ':' && digit(4) && digit(5) && line[6] == ':' && digit(7) &&
               digit(8) && line[9] == '.' && digit(10) && digit(11) && digit(12) && line[13] == ']' && line[14] == ' ';
    }

    /// <summary>The text after a line's stamp (the whole line when it has none).</summary>
    /// <param name="line">One line.</param>
    /// <returns>Its text.</returns>
    std::string Body(const std::string& line)
    {
        return Stamped(line) ? line.substr(Agentmaster::LogFiles::kStampLength) : line;
    }

    /// <summary>Whether a reader that REFUSES to share writing (.NET's FileShare.Read) can open the file now.</summary>
    /// <param name="path">The file.</param>
    /// <returns>True when the open succeeded.</returns>
    bool ExclusiveReaderOpens(const std::wstring& path)
    {
        const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        ::CloseHandle(h);
        return true;
    }

    /// <summary>Polls <paramref name="done"/> every 10 ms for up to <paramref name="timeoutMs"/>.</summary>
    /// <typeparam name="Pred">A callable returning bool.</typeparam>
    /// <param name="done">The condition.</param>
    /// <param name="timeoutMs">The longest wait.</param>
    /// <returns>True when the condition held before the timeout.</returns>
    template <typename Pred>
    bool WaitFor(Pred&& done, uint64_t timeoutMs)
    {
        const uint64_t until = ::GetTickCount64() + timeoutMs;
        while (::GetTickCount64() < until)
        {
            if (done())
            {
                return true;
            }
            ::Sleep(10);
        }
        return done();
    }
}

void TestLogAppender()
{
    using Agentmaster::LogFiles::Appender;
    using Agentmaster::LogFiles::StampRule;
    namespace fs = std::filesystem;

    std::error_code ec;
    const fs::path root = fs::temp_directory_path(ec) / (L"agentmaster-m5-logappender-" + std::to_wstring(::GetCurrentProcessId()));
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
    const std::wstring dir = root.wstring();
    const auto dirFn = [dir]() { return dir; };

    // 1. Records and stamps.
    {
        Appender appender{ 200 };
        appender.Append(L"basic.log", L"first\n", StampRule::AtLineStart, dirFn);
        appender.Append(L"basic.log", L"second\n", StampRule::AtLineStart, dirFn);
        appender.Append(L"basic.log", L"part-", StampRule::AtLineStart, dirFn);
        appender.Append(L"basic.log", L"rest\n", StampRule::AtLineStart, dirFn);
        appender.Append(L"basic.log", L"", StampRule::AtLineStart, dirFn); // writes nothing
        const auto lines = Lines(ReadShared(root / L"basic.log"));
        CHECK(lines.size() == 3, "log appender: three records in the file (an empty record writes nothing)");
        CHECK(lines.size() == 3 && Stamped(lines[0]) && Body(lines[0]) == "first", "log appender: the first line, stamped");
        CHECK(lines.size() == 3 && Stamped(lines[1]) && Body(lines[1]) == "second", "log appender: the second line, stamped, in order");
        CHECK(lines.size() == 3 && Stamped(lines[2]) && Body(lines[2]) == "part-rest",
              "log appender: a partial line and its rest share ONE stamp (AtLineStart)");

        appender.Append(L"always.log", L"x\n", StampRule::Always, dirFn);
        appender.Append(L"always.log", L"y\n", StampRule::Always, dirFn);
        const auto always = Lines(ReadShared(root / L"always.log"));
        CHECK(always.size() == 2 && Stamped(always[0]) && Stamped(always[1]) && Body(always[1]) == "y",
              "log appender: StampRule::Always stamps every record");

        // A line with non-ASCII text arrives as UTF-8.
        appender.Append(L"utf8.log", L"caf\x00E9 \x2014 \x05E9\n", StampRule::AtLineStart, dirFn);
        const auto utf8 = Lines(ReadShared(root / L"utf8.log"));
        CHECK(utf8.size() == 1 && Body(utf8[0]) == "caf\xC3\xA9 \xE2\x80\x94 \xD7\xA9", "log appender: the text is written as UTF-8");
    }

    // 2. The held handle, its readers, the idle close.
    {
        Appender appender{ 200 };
        const std::wstring path = (root / L"held.log").wstring();
        appender.Append(L"held.log", L"one\n", StampRule::AtLineStart, dirFn);
        CHECK(appender.IsOpen(L"held.log") && appender.OpenCount() == 1, "log appender: the file is held open right after its line");
        CHECK(Lines(ReadShared(path)).size() == 1, "log appender: a reader that shares writing reads the file while it is held");
        CHECK(!ExclusiveReaderOpens(path), "log appender: a reader that refuses to share writing is refused while the file is held (Windows' rule; the known limit)");
        CHECK(WaitFor([&] { return !appender.IsOpen(L"held.log"); }, 5000), "log appender: the idle close comes (200 ms here) and lets the file go");
        CHECK(ExclusiveReaderOpens(path), "log appender: after the idle close a reader that refuses to share writing opens the file");
        appender.Append(L"held.log", L"two\n", StampRule::AtLineStart, dirFn);
        const auto lines = Lines(ReadShared(path));
        CHECK(lines.size() == 2 && Body(lines[1]) == "two" && appender.IsOpen(L"held.log"),
              "log appender: the next line opens the file again and appends to it");
    }

    // 3. A rename and a delete while lines keep coming (the idle close never comes: only the timer's check can notice).
    {
        Appender appender{ 400 };
        const std::wstring path = (root / L"moving.log").wstring();
        const std::wstring moved = (root / L"moving.log.1").wstring();
        appender.Append(L"moving.log", L"before\n", StampRule::AtLineStart, dirFn);
        CHECK(::MoveFileExW(path.c_str(), moved.c_str(), 0) != FALSE, "log appender: the file can be renamed while it is held (shared for deleting)");
        int ticks = 0;
        const bool reborn = WaitFor([&] {
            appender.Append(L"moving.log", L"tick " + std::to_wstring(++ticks) + L"\n", StampRule::AtLineStart, dirFn);
            return fs::exists(fs::path{ path });
        }, 5000);
        CHECK(reborn, "log appender: after a rename the timer's check notices and a new file starts at the path while lines keep coming");
        const auto renamed = Lines(ReadShared(moved));
        CHECK(!renamed.empty() && Body(renamed[0]) == "before", "log appender: the renamed file keeps the lines written before the rename");

        const std::wstring gone = (root / L"gone.log").wstring();
        appender.Append(L"gone.log", L"doomed\n", StampRule::AtLineStart, dirFn);
        CHECK(::DeleteFileW(gone.c_str()) != FALSE, "log appender: the file can be deleted while it is held");
        int after = 0;
        const bool back = WaitFor([&] {
            appender.Append(L"gone.log", L"after " + std::to_wstring(++after) + L"\n", StampRule::AtLineStart, dirFn);
            return fs::exists(fs::path{ gone }) && ReadShared(gone).find("after") != std::string::npos;
        }, 5000);
        CHECK(back, "log appender: after a delete the next lines start the file again at its path");
        CHECK(ReadShared(gone).find("doomed") == std::string::npos, "log appender: the new file holds only lines written after the delete");
    }

    // 4. Two appenders (two modules) and two threads writing one file at once: atomic appends.
    {
        Appender first{ 200 };
        Appender second{ 200 };
        constexpr int kEach = 2000;
        std::atomic<bool> go{ false };
        const auto writer = [&](Appender& appender, wchar_t tag) {
            while (!go.load())
            {
                ::SwitchToThread();
            }
            for (int i = 0; i < kEach; ++i)
            {
                appender.Append(L"shared.log", std::wstring{ tag } + L"-" + std::to_wstring(i) + L" padding to make the record a typical length\n", StampRule::AtLineStart, dirFn);
            }
        };
        std::thread a{ writer, std::ref(first), L'A' };
        std::thread b{ writer, std::ref(second), L'B' };
        go = true;
        a.join();
        b.join();
        const auto lines = Lines(ReadShared(root / L"shared.log"));
        std::set<std::string> seen;
        bool allWhole = true;
        for (const auto& line : lines)
        {
            const std::string body = Body(line);
            const bool whole = Stamped(line) && body.size() > 2 && (body[0] == 'A' || body[0] == 'B') && body[1] == '-' &&
                               body.find(" padding to make the record a typical length") != std::string::npos &&
                               body.rfind(" padding") == body.find(" padding");
            allWhole = allWhole && whole;
            seen.insert(body);
        }
        CHECK(lines.size() == 2 * kEach, "log appender: two appenders on one file from two threads: every record is in the file");
        CHECK(allWhole, "log appender: every record is whole (stamped, one tag, one body: no interleaved or overwritten bytes)");
        CHECK(seen.size() == 2 * kEach, "log appender: no record is duplicated or lost");
    }

    // 5. No folder, a missing folder, an idle time of zero.
    {
        Appender appender{ 200 };
        appender.Append(L"nowhere.log", L"x\n", StampRule::AtLineStart, []() { return std::wstring{}; });
        CHECK(!appender.IsOpen(L"nowhere.log") && appender.OpenCount() == 0, "log appender: no folder writes nothing and holds nothing");
        const std::wstring missing = (root / L"no-such-folder").wstring();
        appender.Append(L"missing.log", L"x\n", StampRule::AtLineStart, [missing]() { return missing; });
        CHECK(!appender.IsOpen(L"missing.log") && !fs::exists(root / L"no-such-folder"), "log appender: a missing folder writes nothing and creates nothing");

        Appender never{ 0 };
        never.Append(L"never.log", L"x\n", StampRule::AtLineStart, dirFn);
        CHECK(!never.IsOpen(L"never.log") && Lines(ReadShared(root / L"never.log")).size() == 1,
              "log appender: an idle time of zero writes the line and holds nothing");
    }

    // 6. A destroyed appender closes what it held.
    {
        const std::wstring path = (root / L"closing.log").wstring();
        {
            Appender appender{ 60000 };
            appender.Append(L"closing.log", L"x\n", StampRule::AtLineStart, dirFn);
            CHECK(appender.IsOpen(L"closing.log"), "log appender: (setup) held with a long idle time");
        }
        const HANDLE exclusive = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(exclusive != INVALID_HANDLE_VALUE, "log appender: a destroyed appender closed its handle (an exclusive open succeeds)");
        if (exclusive != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(exclusive);
        }
    }

    // 7. The engine's AppendStateLog goes through the shared appender (the harness's scratch profile).
    {
        const std::wstring marker = L"[log-appender-test] " + std::to_wstring(::GetTickCount64()) + L"\n";
        Agentmaster::AppendStateLog(L"hooks.log", marker);
        Agentmaster::LogFiles::Appender* const shared = Agentmaster::LogFiles::SharedAppender();
        CHECK(shared && shared->IsOpen(L"hooks.log"), "log appender: AppendStateLog holds hooks.log open through the shared appender");
        const std::string log = ReadShared(fs::path{ Agentmaster::AgentmasterStateDir() } / L"hooks.log");
        std::string wanted; // the ASCII marker as the file's bytes, without its '\n'
        for (size_t i = 0; i + 1 < marker.size(); ++i)
        {
            wanted.push_back(static_cast<char>(marker[i]));
        }
        CHECK(log.find(wanted) != std::string::npos, "log appender: AppendStateLog's line is in hooks.log when the call returns");
    }

    fs::remove_all(root, ec);
}
