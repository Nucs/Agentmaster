// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — startup phase timing (header-only, plain Win32; no WinRT, no engine deps).
//
// WHY: "Agentmaster launch is very slow" — we couldn't SEE where the time went. This header lets
// BOTH the WindowsTerminal EXE (WindowEmperor — links TerminalApp.dll, NOT the TerminalAppLib
// static lib, so it can't call the engine's AppendStateLog) AND the DLL (TerminalPage / Engine)
// drop `[startup]` timing lines into the SAME <profile>\hooks.log, on ONE shared clock.
//
// The clock is the PROCESS CREATION time (GetProcessTimes), so every line's `(+<N>ms)` anchor is
// "milliseconds since the process was created" — comparable across the exe/dll boundary and across
// every phase. Reconstruct the whole launch timeline with:  grep '\[startup\]' hooks.log
//
// FORMAT (matches AppendStateLog's [HH:MM:SS.mmm] line stamp so the lines interleave cleanly):
//   [12:34:56.789] [startup] <phase>: <durationMs>ms (+<sinceProcessStartMs>ms)   <- a completed phase
//   [12:34:56.789] [startup] <label> (+<sinceProcessStartMs>ms)                   <- an instant milestone
//
// USAGE:
//   Agentmaster::Startup::ScopedPhase _t{ L"engine-init" };   // logs duration when the scope exits
//   Agentmaster::Startup::Mark(L"entering message loop");     // logs an instantaneous +Nms anchor
//   const auto t0 = ::GetTickCount64(); /* ...work... */
//   Agentmaster::Startup::Phase(L"reopen-scan", ::GetTickCount64() - t0);
//
// SAFETY: Log() resolves the active profile via Agentmaster::Profiles::ResolveProfileDir() (which
// caches), so callers MUST NOT emit a line before the profile is resolved — doing so would cache the
// profile dir prematurely (Rule #15). On the EXE side that means: only after EnsureProfileResolved-
// AtStartup. On the DLL side the profile is always resolved by the time any window lays out. Timing
// itself (GetTickCount64 / GetProcessTimes) touches no profile state and is safe anywhere.

#pragma once

#include <windows.h>

#include <cstdint>
#include <cstdio> // swprintf (timestamp prefix)
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>

#include "LogAppender.h" // UI_THREAD.md §20i: the module's held append handles (one per log file, closed after 250 ms of quiet)
#include "ProfileBootstrap.h" // Agentmaster::Profiles::ResolveProfileDir (the active <profile> dir)

namespace Agentmaster::Startup
{
    // Milliseconds since THIS process was created. The same value in the exe and the dll (one
    // process), so it stitches the EXE-side and DLL-side [startup] lines onto one timeline.
    inline uint64_t SinceProcessStartMs()
    {
        FILETIME create{}, exit{}, kernel{}, user{};
        if (!::GetProcessTimes(::GetCurrentProcess(), &create, &exit, &kernel, &user))
        {
            return 0;
        }
        ULARGE_INTEGER c{};
        c.LowPart = create.dwLowDateTime;
        c.HighPart = create.dwHighDateTime;
        FILETIME nowFt{};
        ::GetSystemTimeAsFileTime(&nowFt);
        ULARGE_INTEGER n{};
        n.LowPart = nowFt.dwLowDateTime;
        n.HighPart = nowFt.dwHighDateTime;
        if (n.QuadPart <= c.QuadPart)
        {
            return 0;
        }
        return (n.QuadPart - c.QuadPart) / 10000ULL; // 100-ns FILETIME ticks -> ms
    }

    namespace detail
    {
        // The same [HH:MM:SS.mmm] prefix AppendStateLog writes, so our lines line up with the hook
        // event stream in the same file.
        inline std::wstring TimestampPrefix()
        {
            SYSTEMTIME st{};
            ::GetLocalTime(&st);
            wchar_t buf[24];
            ::swprintf(buf,
                       24,
                       L"[%02u:%02u:%02u.%03u] ",
                       static_cast<unsigned>(st.wHour),
                       static_cast<unsigned>(st.wMinute),
                       static_cast<unsigned>(st.wSecond),
                       static_cast<unsigned>(st.wMilliseconds));
            return std::wstring{ buf };
        }

        /// <summary>
        /// Writes one whole line, stamped, into the profile's hooks.log through this module's shared appender
        /// (LogAppender.h: one held append handle per log file, closed after 250 ms of quiet), and a copy to the debugger.
        /// </summary>
        /// <param name="line">The line, tag included, without the stamp; a missing trailing '\n' is added.</param>
        /// <remarks>
        /// Best-effort and thread-safe: the EXE's main thread and the DLL's window threads both call it. In the DLL the
        /// appender is the one the engine's AppendStateLog uses (one handle per file in the module); the EXE has its own.
        /// Every append is atomic (FILE_APPEND_DATA), so the EXE's, the DLL's and any other writer's records never overwrite
        /// one another (the C runtime's append, used before, sought the end and then wrote). The folder is resolved only
        /// when the file is (re)opened, outside the appender's lock — through ResolveProfileDir, so the Rule #15 contract of
        /// Phase / Mark / Note (no line before the profile is resolved) is unchanged. Never throws past the copy of
        /// <paramref name="line"/>: a failed write is dropped (the logger has no channel left to report its own failure).
        /// </remarks>
        inline void Write(std::wstring line)
        {
            try
            {
                if (line.empty() || line.back() != L'\n')
                {
                    line.push_back(L'\n');
                }
                // The debugger's copy carries its own stamp; the file's is taken under the appender's lock, at most a few
                // microseconds later, so a file's stamps never run backwards.
                ::OutputDebugStringW((TimestampPrefix() + line).c_str()); // also surface in the debugger / DebugView

                if (::Agentmaster::LogFiles::Appender* const appender = ::Agentmaster::LogFiles::SharedAppender())
                {
                    appender->Append(L"hooks.log", line, ::Agentmaster::LogFiles::StampRule::Always, []() -> std::wstring {
                        return ::Agentmaster::Profiles::ResolveProfileDir();
                    });
                }
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path: a failed line has nowhere left to be reported (only
                // std::bad_alloc from the stamp's concatenation can land here).
            }
        }
    }

    // Log a COMPLETED phase and how long it took: "[startup] <phase>: <durationMs>ms (+<total>ms)".
    inline void Phase(std::wstring_view phase, uint64_t durationMs)
    {
        detail::Write(L"[startup] " + std::wstring{ phase } + L": " + std::to_wstring(durationMs) +
                      L"ms (+" + std::to_wstring(SinceProcessStartMs()) + L"ms)");
    }

    // Log an INSTANTANEOUS milestone: "[startup] <label> (+<total>ms)".
    inline void Mark(std::wstring_view label)
    {
        detail::Write(L"[startup] " + std::wstring{ label } + L" (+" + std::to_wstring(SinceProcessStartMs()) + L"ms)");
    }

    /// <summary>
    /// Log one arbitrary, caller-TAGGED line (e.g. "[path-guard] ...") through the same EXE-safe writer the
    /// [startup] lines use — for an exe-prelude FACT that is not a timing but must still land in the profile's
    /// hooks.log, which the EXE cannot reach through the engine's AppendStateLog (it links TerminalApp.dll, not
    /// the TerminalAppLib static lib).
    /// </summary>
    /// <param name="line">The whole line, tag included, WITHOUT the [HH:MM:SS.mmm] stamp (added here); a missing
    /// trailing newline is added.</param>
    /// <remarks>
    /// Same Rule #15 contract as Phase/Mark: call only after the profile is resolved, or the profile dir is cached
    /// prematurely. Best-effort and non-throwing past argument construction: a failed write is dropped inside
    /// detail::Write (the logger has no channel left to report its own failure).
    /// </remarks>
    /// <exception cref="std::bad_alloc">Only while copying <paramref name="line"/> into the writer's buffer.</exception>
    inline void Note(std::wstring_view line)
    {
        detail::Write(std::wstring{ line });
    }

    // RAII: measure a scope's wall-clock duration and Phase()-log it when the scope exits (including
    // an early return or an exception unwinding through it).
    struct ScopedPhase
    {
        explicit ScopedPhase(std::wstring_view phase) :
            _phase{ phase }, _start{ ::GetTickCount64() } {}
        ~ScopedPhase() { Phase(_phase, ::GetTickCount64() - _start); }

        ScopedPhase(const ScopedPhase&) = delete;
        ScopedPhase& operator=(const ScopedPhase&) = delete;
        ScopedPhase(ScopedPhase&&) = delete;
        ScopedPhase& operator=(ScopedPhase&&) = delete;

    private:
        std::wstring _phase;
        uint64_t _start;
    };
}
