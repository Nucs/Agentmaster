// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — the log files' append handles (header-only; plain Win32 and the standard library, no WinRT and no engine
// dependencies, so the EXE, the DLL, the CLI and the test harness all compile it).
//
// WHY (UI_THREAD.md §20i, item 5 of §20j): every log line used to open its file, write the line and close the file — 132 µs
// on the owner's PC, about 90 % of it the open and the close (an antivirus looks at a modified file when it closes) — under
// one process-wide lock, so a UI-thread line also waited for any worker's line. At rest that is nothing, but in a log storm
// it was the largest part of the UI thread's work: 29 of 159 UI-thread samples (18 %) in 0.8.0.20's bind loop. Here each
// log file keeps ONE append handle while its lines come: a line is one WriteFile into the file cache (2.6 µs measured), and
// it is in the file when the call returns, exactly as before — a crash or a kill of the process loses nothing.
//
// THE HANDLE
// - FILE_APPEND_DATA without FILE_WRITE_DATA: the kernel puts every write at the end of the file, atomically. The writers
//   that append this way — this appender's copy in another module (the EXE has its own) or another process (the CLI, a
//   harness child), the updater's [update] lines, the portable installer's [install] lines — never overwrite one another's
//   records. (The C runtime's append mode, used before, seeks to the end and then writes, so two writers at the same moment
//   could write at the same offset.) ⚠ The conversation-hold gate's PowerShell still appends that way (.NET's
//   FileMode.Append writes at the end it found when it opened; two lines per held start): a record landing between its
//   open and its write can be overwritten, rarely, as before.
// - Shared for reading, writing AND deleting: every reader that itself lets others write (the C runtime, Python, PowerShell's
//   Get-Content, MSYS cat / grep / tail, VS Code, CopyFile / Copy-Item, the e2e driver, the install's tail) reads the file
//   while it is held, and Explorer can delete or rename it (measured: scratchpad logbench, UI_THREAD.md §20i).
//   ⚠ A reader that refuses to share writing (.NET's File.ReadAllText / File.OpenRead: FileShare.Read) cannot open the file
//   while ANY writer holds it — Windows' sharing rules, not a choice made here — so the handle is closed after kIdleCloseMs
//   of quiet: production's hooks.log is then held about 2 % of the time.
// - Closed by a thread-pool timer when its file has been quiet for the idle time, or at once when the timer's check finds
//   the file deleted or renamed under the handle (its path no longer names the handle's file), so a deleted or rotated log
//   starts again at its path within one idle period instead of feeding an unlinked or renamed file.
//
// ⚠ This IS the logging path (ClaudeSpawn.cpp's LOGGING-PATH RECURSION RULE): nothing in here may log, and every catch is
// bare — a failure only loses the line, as a failed per-line open did before.

#pragma once

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace Agentmaster::LogFiles
{
    /// <summary>
    /// How long a log file stays open after its last line before the timer closes it. Measured on production's hooks.log
    /// (0.8.0.21, a 3.9-hour run, 12,178 lines): 250 ms makes 6.8 % of the lines reopen the file and holds it 2.1 % of the
    /// time; 2 s would make 4.8 % reopen but hold it 10.6 % of the time, so a reader that refuses to share writing would
    /// collide five times as often for little gain.
    /// </summary>
    inline constexpr uint64_t kIdleCloseMs = 250;

    /// <summary>The shortest wait the timer is re-armed for: about one tick of the system clock (15.6 ms).</summary>
    inline constexpr uint64_t kMinRecheckMs = 16;

    /// <summary>How long a re-armed close may be delayed so the system can batch it with other timers (power).</summary>
    inline constexpr DWORD kTimerWindowMs = 25;

    /// <summary>The length of the "[HH:MM:SS.mmm] " stamp every stamped record starts with: 15 ASCII characters.</summary>
    inline constexpr size_t kStampLength = 15;

    /// <summary>Which records get the "[HH:MM:SS.mmm] " local-time stamp.</summary>
    enum class StampRule
    {
        /// <summary>
        /// Only a record that starts a line: the previous record of that file ended with '\n', or none was written this run.
        /// AppendStateLog's rule, so a (hypothetical) partial-line caller is never split mid-line. Every current caller
        /// writes whole '\n'-terminated records, so each gets exactly one stamp.
        /// </summary>
        AtLineStart,
        /// <summary>Every record (the startup timer's lines, which it always ends with '\n').</summary>
        Always,
    };

    /// <summary>
    /// Writes the local-time stamp "[HH:MM:SS.mmm] " into the first kStampLength bytes of <paramref name="at"/>. Local
    /// time, so a log line lines up with what the user saw on the screen's clock.
    /// </summary>
    /// <param name="at">At least kStampLength writable bytes; no terminator is written.</param>
    /// <remarks>Never throws; the formatting cannot fail for the values GetLocalTime returns.</remarks>
    inline void WriteStamp(char* at) noexcept
    {
        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char buffer[kStampLength + 1]{};
        ::snprintf(buffer,
                   sizeof(buffer),
                   "[%02u:%02u:%02u.%03u] ",
                   static_cast<unsigned>(st.wHour),
                   static_cast<unsigned>(st.wMinute),
                   static_cast<unsigned>(st.wSecond),
                   static_cast<unsigned>(st.wMilliseconds));
        std::memcpy(at, buffer, kStampLength);
    }

    /// <summary>
    /// Converts UTF-16 text to the UTF-8 bytes the log files hold, after a reserved kStampLength-byte gap that the
    /// appender may fill with the stamp under its lock (one buffer, so the stamp and the text go out in ONE WriteFile —
    /// a record split across two writes could have another writer's record land between its halves).
    /// </summary>
    /// <param name="text">The record's text; a lone surrogate becomes U+FFFD, as WideCharToMultiByte makes it.</param>
    /// <returns>kStampLength spaces followed by the UTF-8 text (just the spaces for an empty text).</returns>
    /// <exception cref="std::bad_alloc">When the buffer cannot be allocated.</exception>
    /// <exception cref="std::length_error">For a text longer than a std::string can hold (never for a log line).</exception>
    inline std::string ToStampedUtf8Buffer(std::wstring_view text)
    {
        std::string out(kStampLength, ' ');
        if (text.empty())
        {
            return out;
        }
        // A record longer than an int can count is cut to what WideCharToMultiByte takes in one call (2 GB of text: never a
        // real log line), so the size arithmetic below cannot overflow.
        const int chars = text.size() > 0x3FFFFFFF ? 0x3FFFFFFF : static_cast<int>(text.size());
        const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), chars, nullptr, 0, nullptr, nullptr);
        if (bytes <= 0)
        {
            return out;
        }
        out.resize(kStampLength + static_cast<size_t>(bytes));
        ::WideCharToMultiByte(CP_UTF8, 0, text.data(), chars, out.data() + kStampLength, bytes, nullptr, nullptr);
        return out;
    }

    /// <summary>
    /// The append handles of one module's log files: one per file name ("hooks.log", "scanner.log", …), opened by the first
    /// line, kept while lines come, closed by a thread-pool timer after the idle time or when the file was deleted or renamed
    /// under it. Thread-safe: any thread may append; the lock is held only for the write itself (an open, a close and the
    /// path check run outside it).
    /// </summary>
    /// <remarks>
    /// ⚠ Never destroy an instance a thread-pool timer may still call: the process-wide one is created by SharedAppender()
    /// and deliberately never destroyed (no static destructor runs at exit, so a line logged during the process's teardown
    /// still finds it, and a late timer callback never touches freed memory). The destructor exists for the tests' own
    /// instances, which it shuts down fully (it waits for the timer's callbacks).
    /// </remarks>
    class Appender
    {
    public:
        /// <summary>Makes an appender with no file open and no timer yet (the timer is made by the first open).</summary>
        /// <param name="idleCloseMs">How long a file stays open after its last line; the tests use a short one, the app
        /// kIdleCloseMs. Zero closes every file right after its line (no holding at all).</param>
        explicit Appender(uint64_t idleCloseMs = kIdleCloseMs) noexcept :
            _idleCloseMs{ idleCloseMs }
        {
        }

        Appender(const Appender&) = delete;
        Appender& operator=(const Appender&) = delete;
        Appender(Appender&&) = delete;
        Appender& operator=(Appender&&) = delete;

        /// <summary>
        /// Shuts the appender down: cancels the timer, waits for a callback in flight, closes every file. For the tests'
        /// own instances only (see the class remarks).
        /// </summary>
        ~Appender()
        {
            try
            {
                // First: no sweep re-arms the timer and no write arms it from here on (a callback already running checks
                // this under the lock), so the cancel below is final.
                std::lock_guard<std::mutex> lock{ _mtx };
                _closing = true;
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path; a destructor must not throw. Only a broken std::mutex throws here.
            }
            if (_timer)
            {
                // Cancel, then wait for a callback already running (it takes _mtx, which nobody holds now) and drop any
                // queued one, so the timer can never run against a destroyed object.
                ::SetThreadpoolTimer(_timer, nullptr, 0, 0);
                ::WaitForThreadpoolTimerCallbacks(_timer, TRUE);
                ::CloseThreadpoolTimer(_timer);
                _timer = nullptr;
            }
            for (auto& slot : _slots)
            {
                if (slot.handle != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(slot.handle);
                    slot.handle = INVALID_HANDLE_VALUE;
                }
            }
        }

        /// <summary>
        /// Appends one record to <c>&lt;folder&gt;\&lt;leaf&gt;</c>: the stamp (by <paramref name="rule"/>) and the text in
        /// ONE write through the file's held handle, opening it first when it is not open. The record is in the file (the
        /// file cache) when this returns, so a crash of the process right after loses nothing.
        /// </summary>
        /// <typeparam name="DirFn">A callable returning the folder (std::wstring, or anything convertible); called only when
        /// the file must be opened, and OUTSIDE the appender's lock, so a resolver that takes locks of its own can never
        /// deadlock against a writer.</typeparam>
        /// <param name="leaf">The file's name inside the folder ("hooks.log"); empty writes nothing.</param>
        /// <param name="line">The record's text, normally one whole line ending in '\n'; empty writes only a stamp when the
        /// rule is Always, and nothing otherwise.</param>
        /// <param name="rule">Which records get the stamp.</param>
        /// <param name="resolveDir">Gives the folder; an empty folder writes nothing (the profile is not known).</param>
        /// <remarks>
        /// Never throws: every failure (no folder, a refused open, a failed write, no memory) loses only this record — the
        /// logger has no channel left to report its own failure. A write through a held handle that fails is retried once
        /// through a fresh open (the handle may have gone bad while the path is fine).
        /// </remarks>
        template <typename DirFn>
        void Append(std::wstring_view leaf, std::wstring_view line, StampRule rule, DirFn&& resolveDir) noexcept
        {
            try
            {
                if (leaf.empty())
                {
                    return;
                }
                // Built before the lock: a long record (an [exc] stack block, an observer census) would otherwise make
                // every other writer wait for its conversion.
                std::string record = ToStampedUtf8Buffer(line);
                const bool lineEmpty = line.empty();
                const bool endsLine = !lineEmpty && line.back() == L'\n';

                // The usual case: the file is open. Failed = the held handle refused the write: it is closed now, and the
                // record goes once more through a fresh open below.
                if (_WriteThroughHeld(leaf, record, lineEmpty, endsLine, rule) == HeldWrite::Written)
                {
                    return;
                }

                // Open outside the lock: the open is the slow part (~120 µs measured, longer while an antivirus looks), and
                // a resolver may take locks of its own.
                const std::wstring dir{ resolveDir() };
                if (dir.empty())
                {
                    return;
                }
                std::wstring path = dir;
                if (path.back() != L'\\' && path.back() != L'/')
                {
                    path.push_back(L'\\');
                }
                path.append(leaf);
                const HANDLE opened = _OpenForAppend(path);
                if (opened == INVALID_HANDLE_VALUE)
                {
                    return; // the record is lost, as a failed per-line open lost it before
                }
                _AdoptAndWrite(leaf, std::move(path), opened, record, lineEmpty, endsLine, rule);
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path (ClaudeSpawn.cpp's LOGGING-PATH RECURSION RULE): logging a log
                // failure would re-enter this appender. Only std::bad_alloc can reach here; the record is lost.
            }
        }

        /// <summary>Whether <paramref name="leaf"/>'s file is held open right now (diagnostics and the tests).</summary>
        /// <param name="leaf">The file's name.</param>
        /// <returns>True while a handle is held for it.</returns>
        bool IsOpen(std::wstring_view leaf) const noexcept
        {
            try
            {
                std::lock_guard<std::mutex> lock{ _mtx };
                const Slot* const slot = _Find(leaf);
                return slot && slot->handle != INVALID_HANDLE_VALUE;
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path. std::mutex::lock can throw std::system_error only on a broken
                // lock; "not open" is the safe answer.
                return false;
            }
        }

        /// <summary>How many of this appender's files are held open right now (diagnostics and the tests).</summary>
        /// <returns>The count of held handles.</returns>
        size_t OpenCount() const noexcept
        {
            try
            {
                std::lock_guard<std::mutex> lock{ _mtx };
                size_t count = 0;
                for (const auto& slot : _slots)
                {
                    count += slot.handle != INVALID_HANDLE_VALUE ? 1 : 0;
                }
                return count;
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path (see IsOpen).
                return 0;
            }
        }

    private:
        /// <summary>One log file's state: its held handle, the file it names, and the stamp rule's line-start flag.</summary>
        struct Slot
        {
            /// <summary>The file's name in the folder ("hooks.log").</summary>
            std::wstring leaf;
            /// <summary>The full path the handle was opened at (the timer's rename check opens it again).</summary>
            std::wstring path;
            /// <summary>The held append handle; INVALID_HANDLE_VALUE while the file is closed.</summary>
            HANDLE handle = INVALID_HANDLE_VALUE;
            /// <summary>The handle's file (volume + file id), read at the open: the path must still name it.</summary>
            FILE_ID_INFO id{};
            /// <summary>Whether <see cref="id"/> could be read (a file system without ids skips the rename check).</summary>
            bool idKnown = false;
            /// <summary>GetTickCount64 at the last write: the idle close counts from it.</summary>
            uint64_t lastWriteTick = 0;
            /// <summary>Bumped at every open, so a check made outside the lock never closes a handle opened after it.</summary>
            uint64_t generation = 0;
            /// <summary>Whether the next record starts a line (AtLineStart's rule). True before the first record of the
            /// run; kept across closes, since the file's last byte does not change when the handle closes.</summary>
            bool atLineStart = true;
        };

        /// <summary>What a write through the held handle did.</summary>
        enum class HeldWrite
        {
            /// <summary>The record is in the file (or there was nothing to write).</summary>
            Written,
            /// <summary>The file is not open: open it and write.</summary>
            NotOpen,
            /// <summary>The held handle refused the write; it is closed now: open the file afresh and write once more.</summary>
            Failed,
        };

        /// <summary>
        /// Opens <paramref name="path"/> for appending: FILE_APPEND_DATA without FILE_WRITE_DATA (every write lands at the
        /// end, atomically), shared for reading, writing and deleting (see the file comment), created when missing.
        /// </summary>
        /// <param name="path">The file.</param>
        /// <returns>The handle, or INVALID_HANDLE_VALUE when the open failed (no folder, access denied, …).</returns>
        static HANDLE _OpenForAppend(const std::wstring& path) noexcept
        {
            return ::CreateFileW(path.c_str(),
                                 FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr,
                                 OPEN_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL,
                                 nullptr);
        }

        /// <summary>Writes all of <paramref name="size"/> bytes through <paramref name="handle"/>.</summary>
        /// <param name="handle">An append handle.</param>
        /// <param name="data">The bytes.</param>
        /// <param name="size">How many.</param>
        /// <returns>True when every byte was written.</returns>
        /// <remarks>A disk file's synchronous WriteFile writes everything or fails; the loop covers a short write
        /// anyway rather than lose the record's tail.</remarks>
        static bool _WriteAll(HANDLE handle, const char* data, size_t size) noexcept
        {
            while (size > 0)
            {
                const DWORD chunk = size > 0x40000000 ? 0x40000000 : static_cast<DWORD>(size);
                DWORD written = 0;
                if (!::WriteFile(handle, data, chunk, &written, nullptr) || written == 0)
                {
                    return false;
                }
                data += written;
                size -= written;
            }
            return true;
        }

        /// <summary>Finds a file's slot (callers hold <see cref="_mtx"/>).</summary>
        /// <param name="leaf">The file's name.</param>
        /// <returns>The slot, or null when the file was never written this run.</returns>
        Slot* _Find(std::wstring_view leaf) noexcept
        {
            // A handful of files per process: a linear scan beats hashing and allocates nothing.
            for (auto& slot : _slots)
            {
                if (slot.leaf == leaf)
                {
                    return &slot;
                }
            }
            return nullptr;
        }

        /// <summary>The const lookup (see the other overload).</summary>
        /// <param name="leaf">The file's name.</param>
        /// <returns>The slot, or null.</returns>
        const Slot* _Find(std::wstring_view leaf) const noexcept
        {
            for (const auto& slot : _slots)
            {
                if (slot.leaf == leaf)
                {
                    return &slot;
                }
            }
            return nullptr;
        }

        /// <summary>
        /// Writes one record through the slot's handle (callers hold <see cref="_mtx"/> and checked the handle): the stamp
        /// goes into the record's reserved gap when the rule wants one, else the gap is skipped.
        /// </summary>
        /// <param name="slot">The file's slot, open.</param>
        /// <param name="record">The record from ToStampedUtf8Buffer; its first kStampLength bytes may be overwritten.</param>
        /// <param name="lineEmpty">Whether the caller's text was empty.</param>
        /// <param name="rule">The stamp rule.</param>
        /// <returns>True when the record is in the file (an unstamped empty record writes nothing and counts as written).</returns>
        static bool _WriteLocked(Slot& slot, std::string& record, bool lineEmpty, StampRule rule) noexcept
        {
            const bool stamp = rule == StampRule::Always || (slot.atLineStart && !lineEmpty);
            if (stamp)
            {
                // The stamp is taken under the lock, so the stamps in a file never run backwards (as before).
                WriteStamp(record.data());
            }
            const size_t from = stamp ? 0 : kStampLength;
            const size_t size = record.size() - from;
            return size == 0 || _WriteAll(slot.handle, record.data() + from, size);
        }

        /// <summary>
        /// The usual path: writes the record through the file's held handle. A handle that refuses the write is taken out of
        /// the slot and closed (outside the lock), and the caller opens the file afresh.
        /// </summary>
        /// <param name="leaf">The file's name.</param>
        /// <param name="record">The record buffer.</param>
        /// <param name="lineEmpty">Whether the caller's text was empty.</param>
        /// <param name="endsLine">Whether the record ends a line (the next one then starts a line).</param>
        /// <param name="rule">The stamp rule.</param>
        /// <returns>Written, NotOpen (open it) or Failed (its handle is closed: open it again).</returns>
        /// <exception cref="std::system_error">Only from a broken std::mutex (never in practice).</exception>
        HeldWrite _WriteThroughHeld(std::wstring_view leaf, std::string& record, bool lineEmpty, bool endsLine, StampRule rule)
        {
            HANDLE refused = INVALID_HANDLE_VALUE;
            {
                std::lock_guard<std::mutex> lock{ _mtx };
                Slot* const slot = _Find(leaf);
                if (!slot || slot->handle == INVALID_HANDLE_VALUE)
                {
                    return HeldWrite::NotOpen;
                }
                if (_WriteLocked(*slot, record, lineEmpty, rule))
                {
                    slot->atLineStart = endsLine;
                    slot->lastWriteTick = ::GetTickCount64();
                    return HeldWrite::Written;
                }
                // The line-start flag stays as it was: the same record is written again through a fresh open.
                refused = slot->handle;
                slot->handle = INVALID_HANDLE_VALUE;
            }
            ::CloseHandle(refused); // outside the lock: a close can wait for an antivirus
            return HeldWrite::Failed;
        }

        /// <summary>
        /// Puts a freshly opened handle into the file's slot (unless another thread opened the file meanwhile: then its handle
        /// is used and this one closed) and writes the record. Arms the idle timer; without a timer (it could not be made)
        /// nothing is held: the handle is closed right after the write, as the per-line open did.
        /// </summary>
        /// <param name="leaf">The file's name.</param>
        /// <param name="path">The full path the handle was opened at.</param>
        /// <param name="opened">The new handle; this call takes ownership of it.</param>
        /// <param name="record">The record buffer.</param>
        /// <param name="lineEmpty">Whether the caller's text was empty.</param>
        /// <param name="endsLine">Whether the record ends a line.</param>
        /// <param name="rule">The stamp rule.</param>
        /// <exception cref="std::bad_alloc">When the slot list cannot grow (the handle is closed first).</exception>
        /// <exception cref="std::system_error">Only from a broken std::mutex (never in practice).</exception>
        void _AdoptAndWrite(std::wstring_view leaf, std::wstring&& path, HANDLE opened, std::string& record, bool lineEmpty, bool endsLine, StampRule rule)
        {
            // Read the new file's identity before the lock: a system call about our own handle, which nobody else sees yet.
            FILE_ID_INFO id{};
            const bool idKnown = ::GetFileInformationByHandleEx(opened, FileIdInfo, &id, sizeof(id)) != FALSE;
            HANDLE spare = INVALID_HANDLE_VALUE; // a handle to close outside the lock
            try
            {
                std::lock_guard<std::mutex> lock{ _mtx };
                Slot* slot = _Find(leaf);
                if (!slot)
                {
                    _slots.emplace_back();
                    slot = &_slots.back();
                    slot->leaf.assign(leaf);
                }
                if (slot->handle == INVALID_HANDLE_VALUE)
                {
                    slot->handle = opened;
                    slot->path = std::move(path);
                    slot->id = id;
                    slot->idKnown = idKnown;
                    slot->generation += 1;
                }
                else
                {
                    spare = opened; // another writer opened it first: keep one handle per file
                }
                opened = INVALID_HANDLE_VALUE; // owned by the slot or by `spare` from here on
                const bool written = _WriteLocked(*slot, record, lineEmpty, rule);
                // The record is done either way (written, or lost after its one retry): the next one starts a line iff
                // this one ended one — the per-line writer's rule, which set the flag whatever the write did.
                slot->atLineStart = endsLine;
                slot->lastWriteTick = ::GetTickCount64();
                if (!written || !_ArmTimerLocked())
                {
                    // A refused write, or no timer to close it later: hold nothing (the next line opens afresh).
                    if (spare == INVALID_HANDLE_VALUE)
                    {
                        spare = slot->handle;
                    }
                    else
                    {
                        // Both handles go: the slot's refused the write (or cannot be closed later), and the spare.
                        ::CloseHandle(slot->handle);
                    }
                    slot->handle = INVALID_HANDLE_VALUE;
                }
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path. Only the slot list's growth (std::bad_alloc) or a broken mutex
                // can throw here; the new handle must not leak, then the failure goes to Append's bare catch.
                if (opened != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(opened);
                }
                if (spare != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(spare);
                }
                throw;
            }
            if (spare != INVALID_HANDLE_VALUE)
            {
                ::CloseHandle(spare);
            }
        }

        /// <summary>
        /// Makes the idle timer at the first open and arms it when it rests (callers hold <see cref="_mtx"/>).
        /// </summary>
        /// <returns>False when no file may be held: the idle time is zero, or the thread pool could not make a timer.</returns>
        bool _ArmTimerLocked() noexcept
        {
            if (_idleCloseMs == 0 || _closing)
            {
                return false;
            }
            if (!_timer)
            {
                _timer = ::CreateThreadpoolTimer(&Appender::_OnTimer, this, nullptr);
                if (!_timer)
                {
                    return false;
                }
            }
            if (!_timerArmed)
            {
                _SetTimerLocked(_idleCloseMs);
                _timerArmed = true;
            }
            return true;
        }

        /// <summary>Arms the one-shot timer to fire <paramref name="dueMs"/> from now (callers hold <see cref="_mtx"/>).</summary>
        /// <param name="dueMs">Milliseconds from now.</param>
        void _SetTimerLocked(uint64_t dueMs) noexcept
        {
            // A negative due time is relative, in 100-ns units.
            ULARGE_INTEGER relative{};
            relative.QuadPart = static_cast<ULONGLONG>(-static_cast<LONGLONG>(dueMs * 10000ULL));
            FILETIME due{};
            due.dwLowDateTime = relative.LowPart;
            due.dwHighDateTime = relative.HighPart;
            ::SetThreadpoolTimer(_timer, &due, 0, kTimerWindowMs);
        }

        /// <summary>The thread-pool timer's callback: runs <see cref="_Sweep"/> on the appender it was made for.</summary>
        /// <param name="instance">The callback instance (unused).</param>
        /// <param name="context">The appender.</param>
        /// <param name="timer">The timer (unused).</param>
        static void CALLBACK _OnTimer(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_TIMER timer) noexcept
        {
            (void)instance;
            (void)timer;
            static_cast<Appender*>(context)->_Sweep();
        }

        /// <summary>
        /// The timer's work, on a thread-pool thread: closes every file quiet for the idle time or deleted under its handle;
        /// checks outside the lock that each file still open is the one its path names (a rename or a delete with POSIX
        /// semantics leaves the handle writing into a file nobody reads), closing those that are not; then re-arms the timer
        /// for the earliest idle deadline, or lets it rest when nothing is open (the next open arms it again).
        /// </summary>
        /// <remarks>
        /// Never throws. On an unexpected failure (no memory) the timer is re-armed for one more idle period, so a held file
        /// is never left without anything that will close it.
        /// </remarks>
        void _Sweep() noexcept
        {
            try
            {
                struct PathCheck
                {
                    std::wstring leaf;
                    std::wstring path;
                    FILE_ID_INFO id;
                    uint64_t generation;
                };
                std::vector<PathCheck> checks;
                std::vector<HANDLE> toClose;
                {
                    std::lock_guard<std::mutex> lock{ _mtx };
                    const uint64_t now = ::GetTickCount64();
                    for (auto& slot : _slots)
                    {
                        if (slot.handle == INVALID_HANDLE_VALUE)
                        {
                            continue;
                        }
                        FILE_STANDARD_INFO standard{};
                        const bool deletePending = ::GetFileInformationByHandleEx(slot.handle, FileStandardInfo, &standard, sizeof(standard)) &&
                                                   standard.DeletePending;
                        if (now - slot.lastWriteTick >= _idleCloseMs || deletePending)
                        {
                            toClose.push_back(slot.handle);
                            slot.handle = INVALID_HANDLE_VALUE;
                            continue;
                        }
                        if (slot.idKnown)
                        {
                            checks.push_back(PathCheck{ slot.leaf, slot.path, slot.id, slot.generation });
                        }
                    }
                }

                // Outside the lock (an open of the path, ~tens of µs): which still-open files did their path lose?
                std::vector<size_t> lost;
                for (size_t i = 0; i < checks.size(); ++i)
                {
                    if (!_PathStillNames(checks[i].path, checks[i].id))
                    {
                        lost.push_back(i);
                    }
                }

                {
                    std::lock_guard<std::mutex> lock{ _mtx };
                    for (const size_t i : lost)
                    {
                        Slot* const slot = _Find(checks[i].leaf);
                        // The generation guards a handle opened after the check (a writer reopened the file meanwhile).
                        if (slot && slot->handle != INVALID_HANDLE_VALUE && slot->generation == checks[i].generation)
                        {
                            toClose.push_back(slot->handle);
                            slot->handle = INVALID_HANDLE_VALUE;
                        }
                    }
                    uint64_t next = UINT64_MAX;
                    const uint64_t now = ::GetTickCount64();
                    for (const auto& slot : _slots)
                    {
                        if (slot.handle == INVALID_HANDLE_VALUE)
                        {
                            continue;
                        }
                        const uint64_t idle = now - slot.lastWriteTick;
                        const uint64_t left = idle >= _idleCloseMs ? 0 : _idleCloseMs - idle;
                        next = left < next ? left : next;
                    }
                    if (next == UINT64_MAX || _closing)
                    {
                        _timerArmed = false; // nothing open (the next open arms it), or the appender is being destroyed
                    }
                    else
                    {
                        _SetTimerLocked(next < kMinRecheckMs ? kMinRecheckMs : next);
                    }
                }
                // Outside the lock: a close can wait for an antivirus's look at the file.
                for (const HANDLE handle : toClose)
                {
                    ::CloseHandle(handle);
                }
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE — the logging path (and a thread-pool callback must not throw). Keep something that
                // will close the held files: one more idle period.
                try
                {
                    std::lock_guard<std::mutex> lock{ _mtx };
                    if (!_closing)
                    {
                        _SetTimerLocked(_idleCloseMs);
                        _timerArmed = true;
                    }
                }
                catch (...)
                {
                    // ⚠ DELIBERATELY BARE — the logging path. The held files then stay open until the process ends
                    // (their records still reach the file; only the idle close is lost).
                }
            }
        }

        /// <summary>
        /// Whether <paramref name="path"/> still names the file a held handle writes (volume + file id).
        /// </summary>
        /// <param name="path">The path the handle was opened at.</param>
        /// <param name="id">The handle's file, read at the open.</param>
        /// <returns>False when the path is gone (deleted, renamed away) or names another file (a rotated log); true when it
        /// still names the file, or when it cannot be told (a refused open, no file id): keep writing, as before.</returns>
        static bool _PathStillNames(const std::wstring& path, const FILE_ID_INFO& id) noexcept
        {
            // Attributes only: an open that reads no data, shared every way, so it never disturbs a reader or a writer.
            const HANDLE probe = ::CreateFileW(path.c_str(),
                                               FILE_READ_ATTRIBUTES,
                                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                               nullptr,
                                               OPEN_EXISTING,
                                               FILE_ATTRIBUTE_NORMAL,
                                               nullptr);
            if (probe == INVALID_HANDLE_VALUE)
            {
                const DWORD error = ::GetLastError();
                return !(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
            }
            FILE_ID_INFO now{};
            const bool known = ::GetFileInformationByHandleEx(probe, FileIdInfo, &now, sizeof(now)) != FALSE;
            ::CloseHandle(probe);
            if (!known)
            {
                return true;
            }
            return now.VolumeSerialNumber == id.VolumeSerialNumber && std::memcmp(&now.FileId, &id.FileId, sizeof(now.FileId)) == 0;
        }

        /// <summary>Guards <see cref="_slots"/>, <see cref="_timerArmed"/> and the timer's arming; held only for a write, a
        /// slot lookup or the timer's bookkeeping — never for an open, a close or a path check.</summary>
        mutable std::mutex _mtx;
        /// <summary>One slot per file name ever written this run (a handful).</summary>
        std::vector<Slot> _slots;
        /// <summary>The idle close's thread-pool timer, made at the first open; null until then, or when it could not be
        /// made (nothing is held then).</summary>
        PTP_TIMER _timer = nullptr;
        /// <summary>Whether the timer is set to fire; false while it rests with no file open.</summary>
        bool _timerArmed = false;
        /// <summary>Set by the destructor (the tests' instances): nothing arms the timer any more, so its cancel is final.</summary>
        bool _closing = false;
        /// <summary>How long a file stays open after its last line (zero: never held).</summary>
        const uint64_t _idleCloseMs;
    };

    /// <summary>
    /// The appender every log writer of this MODULE shares (the DLL's AppendStateLog and its startup timer use one; the EXE's
    /// startup timer has its own, a separate module): created at the first line, deliberately never destroyed (see the
    /// Appender remarks).
    /// </summary>
    /// <returns>The appender, or null when it could not be allocated (the line is then lost, as any failed write is).</returns>
    inline Appender* SharedAppender() noexcept
    {
        // A C++ "magic static": initialized once, thread-safe. std::nothrow, so a failed allocation is a null and never a
        // throw out of a noexcept function (std::terminate).
        static Appender* const instance = new (std::nothrow) Appender{};
        return instance;
    }
}
