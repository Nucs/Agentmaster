// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — ONE LIVE INSTANCE PER PROFILE: what a launch that lost its profile to a running instance does on its way out
// (header-only, plain Win32; no WinRT, no engine deps — the WindowsTerminal EXE includes it, like ProfileBootstrap.h).
//
// WHY (2026-11-23, the duplicate workspaces): production was started WITH ADMINISTRATOR RIGHTS. Its single-instance name carries
// " Admin" (WindowEmperor.cpp, upstream's rule: an elevated Windows Terminal never takes command lines from a normal one), and
// COM never hands a normal-rights client's activation to a class object an elevated process registered. So each click on one of
// its notifications made Windows start `Agentmaster.exe -ToastActivated -Embedding` with NORMAL rights: a second Emperor that
// missed the single-instance mutex, opened the same profile without a word (an -Embedding launch never showed the "profile in
// use" question), reopened all 4 windows (~1,075 tab refs), and woke a second claude on conversations the first instance was
// running. It happened twice in 25 minutes.
//
// THE RULE (the user's: "machine-wide guards, race-condition safe, where the latest dies; prod and dev keep separate mutexes"):
// the profile's instance mutex is taken in the machine-wide namespace (ProfileBootstrap.h, Global\Agentmaster.profile.<hash>,
// plus the older Local\ name), and a launch that finds it held EXITS — interactive or not, with any rights. The kernel decides who
// was first, so two launches at the same instant leave exactly one. A release and a dev install keep separate mutexes because they
// keep separate profiles (~/.agentmaster, ~/.agentmaster-dev); two installs pointed at one folder are exactly the case the rule
// exists for. On its way out the launch brings the running instance to the front (BringProfileHolderForward), says why in the
// profile's hooks.log (DescribeHeldProfileExit), and — only for an interactive launch whose holder it could not show — says so in
// a box (HeldProfileNoticeText). It never hands its command line over: Windows refuses a normal-rights process's message to an
// administrator window (UIPI), and allowing it would let any normal process type commands into an elevated terminal.
//
// The pure parts are unit-tested by the m5 harness (tests_spawn_sched.cpp, TestInstanceGuard); BringProfileHolderForward touches
// other processes' windows and is verified by hand (PROFILES.md §2e).

#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace Agentmaster::InstanceGuard
{
    /// <summary>
    /// The window class of every Agentmaster app window (IslandWindow.cpp's XAML_HOSTING_WINDOW_CLASS_NAME). The running
    /// instance's front window is found by it; keep the two in step, or BringProfileHolderForward finds no window and an
    /// interactive later launch shows its box instead of the running app.
    /// </summary>
    inline constexpr wchar_t kAppWindowClass[] = L"CASCADIA_HOSTING_WINDOW_CLASS";

    /// <summary>
    /// The segment an ELEVATED Emperor appends to its window class / single-instance mutex name, right after the branding
    /// (WindowEmperor.cpp, upstream). It is the only difference between an install's two elevation variants.
    /// </summary>
    inline constexpr std::wstring_view kAdminClassSegment = L" Admin";

    /// <summary>
    /// PURE: this install's Emperor window class at the OTHER elevation — the name an instance of the same package (or the same
    /// unpackaged exe) running with the other rights registered. A launch that lost the profile to such an instance finds that
    /// instance's hidden Emperor window by it (FindWindowW), and through its process the app windows to bring forward.
    /// </summary>
    /// <param name="className">This process's own class name, built by WindowEmperor (branding, " Admin" when elevated, the
    /// package family or the exe hash, the user-SID hash).</param>
    /// <param name="brandingEnd">The class name's length right after the branding: where " Admin" goes (or sits).</param>
    /// <param name="elevated">Whether THIS process runs elevated (so its own name carries " Admin").</param>
    /// <returns>The other variant: " Admin" removed when <paramref name="elevated"/> and present at <paramref name="brandingEnd"/>,
    /// inserted there otherwise. A <paramref name="brandingEnd"/> past the end, or an elevated name without the segment at that
    /// place (a caller that measured wrong), returns the name unchanged: FindWindowW then finds this process's own class, whose
    /// window does not exist yet (the Emperor creates it later), so nothing is raised — never a wrong window.</returns>
    /// <exception cref="std::bad_alloc">The returned string could not be allocated.</exception>
    inline std::wstring ElevationVariantClassName(std::wstring_view className, size_t brandingEnd, bool elevated)
    {
        std::wstring out{ className };
        if (brandingEnd > out.size())
        {
            return out;
        }
        if (elevated)
        {
            // Remove the segment only where WindowEmperor put it: a branding text that happened to contain " Admin" elsewhere must
            // stay intact.
            if (out.compare(brandingEnd, kAdminClassSegment.size(), kAdminClassSegment) == 0)
            {
                out.erase(brandingEnd, kAdminClassSegment.size());
            }
            return out;
        }
        out.insert(brandingEnd, kAdminClassSegment);
        return out;
    }

    /// <summary>What BringProfileHolderForward found and did, for the exit's log line.</summary>
    struct HolderSurfaceResult
    {
        /// <summary>The running instance's process (its Emperor window's owner); 0 when no such Emperor window was found.</summary>
        DWORD holderPid{};
        /// <summary>The app window brought forward (the topmost visible one of that process); null when it has none yet.</summary>
        HWND window{};
        /// <summary>The window was minimized and was asked to restore (ShowWindowAsync, which Windows may refuse across rights).</summary>
        bool restored{};
        /// <summary>SetForegroundWindow succeeded. False: Windows kept the focus (this process had no foreground right), and the
        /// window's taskbar button was flashed instead.</summary>
        bool foreground{};
    };

    /// <summary>
    /// Brings the running instance's front window forward — the visible answer to a launch that lost the profile (a Start-menu
    /// click, a notification click, Open in Agentmaster). The instance is found by its Emperor window (<paramref
    /// name="holderEmperorClass"/>: this install at the other elevation, ElevationVariantClassName), its process by that window,
    /// and the window to raise as the TOPMOST visible app window of that process (EnumWindows walks in Z order) — the one the user
    /// last looked at. A minimized window is asked to restore; SetForegroundWindow follows (a toast's process may have no right to
    /// take the foreground: the taskbar button flashes instead).
    /// </summary>
    /// <param name="holderEmperorClass">The Emperor window class to look for.</param>
    /// <returns>What was found and done; an empty result when no such instance runs in this desktop (another Windows session,
    /// another install of other files — then nothing changes on the screen).</returns>
    /// <remarks>
    /// Touches only other processes' WINDOWS (find, restore, foreground, flash) — never their state, never a message they act on —
    /// so it is safe across rights: Windows lets a normal-rights process raise an administrator window (the taskbar does it), and
    /// refuses what could do harm. Never throws: every call is a plain Win32 call whose failure only leaves a field unset.
    /// </remarks>
    inline HolderSurfaceResult BringProfileHolderForward(const std::wstring& holderEmperorClass) noexcept
    {
        HolderSurfaceResult result;
        if (holderEmperorClass.empty())
        {
            return result;
        }
        // The Emperor's window is a hidden TOP-LEVEL window (not HWND_MESSAGE: it must receive broadcasts such as
        // WM_QUERYENDSESSION), so FindWindowW finds it, across rights as well.
        const HWND emperor = ::FindWindowW(holderEmperorClass.c_str(), nullptr);
        if (!emperor || !::GetWindowThreadProcessId(emperor, &result.holderPid) || result.holderPid == 0)
        {
            result.holderPid = 0;
            return result;
        }
        struct Search
        {
            DWORD pid{};
            HWND found{};
        } search{ result.holderPid, nullptr };
        // EnumWindows walks the top-level windows in Z order, topmost first: the first visible app window of the holder is the
        // one the user saw last, and raising it is what a single-instance app's second launch is expected to do.
        ::EnumWindows(
            [](HWND hwnd, LPARAM lp) -> BOOL {
                auto* const s = reinterpret_cast<Search*>(lp);
                DWORD owner = 0;
                if (!::GetWindowThreadProcessId(hwnd, &owner) || owner != s->pid || !::IsWindowVisible(hwnd))
                {
                    return TRUE;
                }
                wchar_t cls[64]{};
                if (::GetClassNameW(hwnd, cls, static_cast<int>(ARRAYSIZE(cls))) > 0 && std::wstring_view{ cls } == kAppWindowClass)
                {
                    s->found = hwnd;
                    return FALSE; // stop: the topmost one is the answer
                }
                return TRUE;
            },
            reinterpret_cast<LPARAM>(&search));
        result.window = search.found;
        if (!result.window)
        {
            return result; // the instance has no window yet (it is still starting): nothing to raise
        }
        if (::IsIconic(result.window))
        {
            // Async: a synchronous ShowWindow on another process's window would wait for its UI thread, which may be busy for
            // minutes in a restore; the restore lands whenever that thread pumps.
            result.restored = ::ShowWindowAsync(result.window, SW_RESTORE) != FALSE;
        }
        result.foreground = ::SetForegroundWindow(result.window) != FALSE;
        if (!result.foreground)
        {
            // Windows' foreground lock kept the focus where it was: flash the taskbar button, so the click still points somewhere.
            FLASHWINFO flash{ sizeof(flash) };
            flash.hwnd = result.window;
            flash.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
            ::FlashWindowEx(&flash);
        }
        return result;
    }

    /// <summary>Which kind of launch lost the profile — its words in the exit's log line.</summary>
    enum class LaunchKind
    {
        /// <summary>A launch a person made (Start menu, taskbar, Open in Agentmaster, a shortcut, a command line).</summary>
        Normal,
        /// <summary>Windows started the app for a click on one of its notifications (`-ToastActivated -Embedding`).</summary>
        ToastClick,
        /// <summary>Windows started the app as a COM server for anything else (`-Embedding`: a default-terminal handoff).</summary>
        Embedding,
    };

    /// <summary>
    /// PURE: the hooks.log line of a launch that exits because another live instance holds its profile — the evidence a later
    /// "nothing happened when I clicked" or "why did the window jump" is answered from. It names the rule, the profile, what kind
    /// of launch it was and with which rights, and what became of the running instance's window.
    /// </summary>
    /// <param name="profileDir">The profile folder both launches resolved.</param>
    /// <param name="kind">The kind of launch that exits.</param>
    /// <param name="elevated">Whether the exiting launch runs with administrator rights.</param>
    /// <param name="surfaced">What BringProfileHolderForward found and did.</param>
    /// <returns>The whole line, tag included, without the time stamp (StartupTiming.h's Note adds it).</returns>
    /// <exception cref="std::bad_alloc">The line could not be built.</exception>
    inline std::wstring DescribeHeldProfileExit(std::wstring_view profileDir, LaunchKind kind, bool elevated, const HolderSurfaceResult& surfaced)
    {
        std::wstring line = L"[instance] this launch exits: another live Agentmaster holds the profile ";
        line += profileDir;
        line += L" (one live instance per profile, machine-wide; the later launch exits); this launch: ";
        switch (kind)
        {
        case LaunchKind::ToastClick:
            line += L"a notification click (-ToastActivated -Embedding)";
            break;
        case LaunchKind::Embedding:
            line += L"a COM activation (-Embedding)";
            break;
        default:
            line += L"a normal launch";
            break;
        }
        line += elevated ? L", with administrator rights" : L", with normal rights";
        if (surfaced.holderPid == 0)
        {
            // No Emperor of this install at the other elevation: the holder runs in another Windows session, is another install
            // (other files, or dev and release pointed at one folder), or is this install at the SAME rights in another session.
            line += L"; the running instance was not found in this desktop (another Windows session, or another install on this profile)";
        }
        else if (!surfaced.window)
        {
            line += L"; the running instance (pid " + std::to_wstring(surfaced.holderPid) + L") has no window yet (it is still starting)";
        }
        else
        {
            line += L"; the running instance (pid " + std::to_wstring(surfaced.holderPid) + L") was " +
                    (surfaced.foreground ? std::wstring{ L"brought to the front" } : std::wstring{ L"not given the focus by Windows: its taskbar button flashes" }) +
                    (surfaced.restored ? L" (restored from minimized)" : L"");
        }
        return line;
    }

    /// <summary>
    /// PURE: the box an INTERACTIVE launch shows when it exits and could not bring the running instance forward (another Windows
    /// session, another install on the same profile, or an instance with no window yet) — without it, a click on Agentmaster's icon
    /// would seem to do nothing at all. A COM launch (a notification click, a default-terminal handoff) never shows it: no dialog
    /// may wait on a launch nobody watches.
    /// </summary>
    /// <param name="profileDir">The profile folder the running instance holds.</param>
    /// <returns>The box's text.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring HeldProfileNoticeText(std::wstring_view profileDir)
    {
        std::wstring text = L"Agentmaster is already running on the profile\n\n    ";
        text += profileDir;
        text += L"\n\nin another Windows session, as another install, or with other rights (one started as administrator runs apart "
                L"from a normal one). Only one Agentmaster runs on a profile at a time, so this one closes.\n\n"
                L"Switch to the running Agentmaster, or close it and start this one again.";
        return text;
    }

    /// <summary>
    /// PURE: the [startup] line an instance running WITH ADMINISTRATOR RIGHTS writes once at its start. It is the first thing to look
    /// for when notification clicks "do nothing" or Open in Agentmaster only brings the window forward: both come from processes
    /// with normal rights, which exit at the profile's guard and cannot hand their command line to an administrator window.
    /// </summary>
    /// <returns>The whole line, tag included, without the time stamp.</returns>
    /// <exception cref="std::bad_alloc">The line could not be built.</exception>
    inline std::wstring ElevatedStartNote()
    {
        return L"[startup] running with administrator rights (elevated): this instance alone runs on its profile; a launch with normal "
               L"rights (a Start-menu click, a notification click, Open in Agentmaster) brings it to the front and exits without handing "
               L"its command line over, and every tab - each claude and every tool it runs - has administrator rights";
    }
}
