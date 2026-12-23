// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
// Modifications (c) 2026 Eli Belash (Agentmaster), licensed under AGPL-3.0-or-later. See LICENSE.

#include "pch.h"
#include "WindowEmperor.h"

#include <CoreWindow.h>
#include <ScopedResourceLoader.h>
#include <WtExeUtils.h>
#include <til/hash.h>
#include <wil/token_helpers.h>
#include <winrt/TerminalApp.h>
#include <sddl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <appmodel.h> // Agentmaster: GetCurrentPackageFamilyName (package-distinct single-instance identity)

#include "AppHost.h"
#include "resource.h"
#include "VirtualDesktopUtils.h"
#include "../../types/inc/User32Utils.hpp"
#include "../../types/inc/utils.hpp"

// Agentmaster (M10 Increment 3; PERSISTENCE.md §13.5): the open-at-exit reopen scan parses the
// manifest + sorts the record dir here (the Emperor links TerminalApp.dll, not the static lib).
#include <algorithm>
#include <fstream>
#include <iterator>
#include <unordered_set>

// Agentmaster: the per-install state PROFILE — resolved (and, on an install's first launch,
// PICKED: Portable / Default / Development / Browse…) before anything reads persisted state. Header-only
// on purpose: the Emperor links TerminalApp.dll, not the TerminalAppLib static lib.
#include "../TerminalApp/AgentMaster/ProfileBootstrap.h"
// Agentmaster: the in-app updater — the startup GitHub-release check + prompt, run BEFORE the
// window-restoration prompt below. Header-only + pure Win32 for the same reason as ProfileBootstrap.
#include "../TerminalApp/AgentMaster/Updater.h"
// Agentmaster (portable install): a portable copy's first-launch "Where should Agentmaster live?"
// question + the launcher-stub handoff + the --uninstall-portable flag (header-only, pure Win32).
#include "../TerminalApp/AgentMaster/PortableInstall.h"
// Agentmaster (doc/agentmaster/CMD_PATH_LIMIT.md): the PATH-length guard — HandleCommandlineArgs compacts the
// process PATH first thing so cmd.exe (Claude's Ctrl+G editor launch, our .cmd updaters) can still resolve commands.
#include "../TerminalApp/AgentMaster/CmdPathLimit.h"
// Agentmaster: [startup] phase timing — see where the (slow) launch spends its time. Header-only,
// shares one process-creation clock with the dll-side TerminalPage/Engine lines in the same hooks.log.
#include "../TerminalApp/AgentMaster/StartupTiming.h"
// Agentmaster (doc/agentmaster/STARTUP_GUARD.md): the known-folder pre-warm that prevents the NVIDIA-driver startup
// deadlock + the startup-hang watchdog around App{} + ReloadSettings. Header-only + pure Win32.
#include "../TerminalApp/AgentMaster/StartupGuard.h"
// Agentmaster (PERSISTENCE.md §17): the version-change snapshot of the profile's state files, before this run writes any.
// Header-only + pure Win32 (StateBackups.h).
#include "../TerminalApp/AgentMaster/StateBackups.h"
// Agentmaster: the launch SPLASH — a lightweight Win32 loading window on its OWN thread, so it keeps
// animating while the UI thread is blocked in session/window restore. Header-only + pure Win32.
#include "../TerminalApp/AgentMaster/Splash.h"
// Agentmaster (doc/agentmaster/CLI.md §2b): every dialog this exe opens is echoed to the console of the command that
// started it (DialogEcho.h + CallerSink.h), and a dialog the running app opens for a command line handed to it is sent
// back to the sender (HandoffReply). Header-only, plain Win32.
#include "../TerminalApp/AgentMaster/DialogEcho.h"
// Agentmaster (PERSISTENCE.md §18): the "Reopen your N previous Agentmaster windows?" question with its "Remember my
// choice" check box, and the remembered choice (AppSettings::reopenWindowsAtStart) read and written in settings.json.
// Header-only, plain Win32, for the same reason as Updater.h: the exe cannot reach the engine's settings code.
#include "../TerminalApp/AgentMaster/ReopenWindowsPrompt.h"
// Agentmaster (one live instance per profile, 2026-11-23; PROFILES.md §2e): what a launch that lost its profile to a running
// instance does on its way out — bring that instance forward, say why in hooks.log, and (an interactive launch whose holder it
// could not show) say so in a box. Header-only, plain Win32.
#include "../TerminalApp/AgentMaster/InstanceGuard.h"

using namespace winrt;
using namespace winrt::Microsoft::Terminal;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Windows::Foundation;
using namespace ::Microsoft::Console;
using namespace std::chrono_literals;
using VirtualKeyModifiers = winrt::Windows::System::VirtualKeyModifiers;

#ifdef _WIN64
static constexpr ULONG_PTR TERMINAL_HANDOFF_MAGIC = 0x4c414e494d524554; // 'TERMINAL'
#else
static constexpr ULONG_PTR TERMINAL_HANDOFF_MAGIC = 0x4d524554; // 'TERM'
#endif

// Agentmaster: the hourly in-app update autocheck — a WM_TIMER on the emperor's message window
// (_window). The id is arbitrary but must be unique among _window's timers (it has no others).
static constexpr UINT_PTR AM_UPDATE_CHECK_TIMER_ID = 0xA3D7;
static constexpr UINT AM_UPDATE_CHECK_INTERVAL_MS = 60u * 60u * 1000u; // 1 hour

// Agentmaster (Updater.h RunningStampKeeper; UPDATER.md "Quiet after a restart"): this process's running stamp,
// <profile>\last-seen-running.json. The launch reads the previous run's copy and writes its own before the startup update
// check (HandleCommandlineArgs), which offers no update within 20 minutes of the previous run; a thread-pool timer keeps it
// fresh every minute (_setupUpdateAutocheck); a normal close marks it closed (the end of the message loop, WM_ENDSESSION).
// File-static rather than a WindowEmperor member so WindowEmperor.h, which main.cpp and AppHost.cpp include too, needs no
// Updater.h; one per process either way, because the Emperor is. Its constructor touches nothing (no Win32 call before
// main), and its destructor never runs (the process ends in TerminateProcess) — if it did, it would stop the timer first.
static ::Agentmaster::Updater::RunningStampKeeper g_amRunningStamp;

extern "C" IMAGE_DOS_HEADER __ImageBase;

// A convenience function around CommandLineToArgv.
static std::vector<winrt::hstring> commandlineToArgArray(const wchar_t* commandLine)
{
    int argc = 0;
    const wil::unique_hlocal_ptr<LPWSTR> argv{ CommandLineToArgvW(commandLine, &argc) };
    argc = std::max(argc, 0);

    std::vector<winrt::hstring> args;
    args.reserve(argc);
    for (int i = 0; i < argc; i++)
    {
        args.emplace_back(argv.get()[i]);
    }
    return args;
}

// Returns the length of a double-null encoded string *excluding* the trailing double-null character.
static wil::zwstring_view stringFromDoubleNullTerminated(const wchar_t* beg)
{
    auto end = beg;

    for (; *end; end += wcsnlen(end, SIZE_T_MAX) + 1)
    {
    }

    return { beg, gsl::narrow_cast<size_t>(end - beg) };
}

// Appends an uint32_t to a byte vector.
static void serializeUint32(std::vector<uint8_t>& out, uint32_t value)
{
    out.insert(out.end(), reinterpret_cast<const uint8_t*>(&value), reinterpret_cast<const uint8_t*>(&value) + sizeof(value));
}

// Parses an uint32_t from the input iterator. Performs bounds-checks.
// Returns an iterator that points past it.
static const uint8_t* deserializeUint32(const uint8_t* it, const uint8_t* end, uint32_t& val)
{
    if (static_cast<size_t>(end - it) < sizeof(uint32_t))
    {
        throw std::out_of_range("Not enough data for uint32_t");
    }
    val = *reinterpret_cast<const uint32_t*>(it);
    return it + sizeof(uint32_t);
}

// Writes a null-terminated string to `out`: A uint32_t length prefix,
// *including null byte*, followed by the string data, followed by the null-terminator.
static void serializeString(std::vector<uint8_t>& out, wil::zwstring_view str)
{
    const auto ptr = reinterpret_cast<const uint8_t*>(str.data());
    const auto len = str.size() + 1;
    serializeUint32(out, gsl::narrow<uint32_t>(len));
    out.insert(out.end(), ptr, ptr + len * sizeof(wchar_t));
}

// Counter-part to `serializeString`. Performs bounds-checks.
// Returns an iterator that points past it.
static const uint8_t* deserializeString(const uint8_t* it, const uint8_t* end, wil::zwstring_view& str)
{
    uint32_t len;
    it = deserializeUint32(it, end, len);

    size_t bytes{};
    if (!SUCCEEDED(SizeTMult(static_cast<size_t>(len), sizeof(wchar_t), &bytes)) || bytes == 0 || static_cast<size_t>(end - it) < bytes)
    {
        throw std::out_of_range("Not enough data for string content");
    }

    str = { reinterpret_cast<const wchar_t*>(it), len - 1 };
    return it + bytes;
}

struct Handoff
{
    wil::zwstring_view args;
    wil::zwstring_view env;
    wil::zwstring_view cwd;
    uint32_t show;
    // Agentmaster (CallerSink.h HandoffReply): the sender's reply section, a 5th field that only a sender with a caller
    // sink appends. Empty from an older sender (its payload ends after `show`).
    wil::zwstring_view reply;
};

// Serializes all relevant parameters to a byte blob for a WM_COPYDATA message.
// This allows us to hand off an invocation to an existing instance of the Terminal.
// Agentmaster: `reply` (the HandoffReply section's name) is appended as a 5th string when not empty. An older receiver
// reads the four fields it knows and ignores the rest (deserializeHandoffPayload never required the end of the data).
static std::vector<uint8_t> serializeHandoffPayload(int nCmdShow, std::wstring_view reply = {})
{
    const auto args = GetCommandLineW();
    const wil::unique_environstrings_ptr envMem{ GetEnvironmentStringsW() };
    const auto env = stringFromDoubleNullTerminated(envMem.get());
    const auto cwd = wil::GetCurrentDirectoryW<std::wstring>();

    std::vector<uint8_t> out;
    serializeString(out, args);
    serializeString(out, env);
    serializeString(out, cwd);
    serializeUint32(out, static_cast<uint32_t>(nCmdShow));
    if (!reply.empty())
    {
        const std::wstring terminated{ reply }; // serializeString wants a zero-terminated view
        serializeString(out, terminated);
    }
    return out;
}

// Counterpart to serializeHandoffPayload.
static Handoff deserializeHandoffPayload(const uint8_t* beg, const uint8_t* end)
{
    Handoff result{};
    auto it = beg;
    it = deserializeString(it, end, result.args);
    it = deserializeString(it, end, result.env);
    it = deserializeString(it, end, result.cwd);
    it = deserializeUint32(it, end, result.show);
    // Agentmaster: the optional reply section's name (CallerSink.h HandoffReply), only when a sender appended one. A
    // malformed tail throws like any other field, which the WM_COPYDATA handler already contains.
    if (it != end)
    {
        it = deserializeString(it, end, result.reply);
    }
    return result;
}

// Either acquires unique ownership over the given `className` mutex,
// or attempts to pass the commandline to the existing instance.
static wil::unique_mutex acquireMutexOrAttemptHandoff(const wchar_t* className, int nCmdShow)
{
    // Agentmaster (CallerSink.h HandoffReply; doc/agentmaster/CLI.md §2b): when this command line is handed to the
    // running app, a dialog it opens there (Windows Terminal's --help / --version / command-line error box) cannot
    // reach OUR caller's console. A reply section, named in the payload, lets the running app write it back before its
    // WM_COPYDATA handler returns; it is created only when this process has a caller to echo to.
    auto reply = ::Agentmaster::HandoffReply::Create(::Agentmaster::CallerSink::Active());
    const auto closeReply = wil::scope_exit([&]() noexcept { ::Agentmaster::HandoffReply::Close(reply); });

    // If the process that owns the mutex has not finished creating the window yet,
    // FindWindowW will return nullptr. We'll retry a few times just in case.
    // At the 1.5x growth rate, this will retry up to ~30s in total.
    for (DWORD sleep = 50; sleep < 10000; sleep += sleep / 2)
    {
        wil::unique_mutex mutex{ CreateMutexW(nullptr, TRUE, className) };
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            mutex.reset();
        }
        if (mutex)
        {
            return mutex;
        }

        // I found that FindWindow() with no other filters is substantially faster than
        // using FindWindowEx() and restricting the search to just HWND_MESSAGE windows.
        // In both cases it's quite fast though at ~1us/op vs ~3us/op (good old Win32 <3).
        if (const auto hwnd = FindWindowW(className, nullptr))
        {
            auto payload = serializeHandoffPayload(nCmdShow, reply.name);
            const COPYDATASTRUCT cds{
                .dwData = TERMINAL_HANDOFF_MAGIC,
                .cbData = gsl::narrow<DWORD>(payload.size()),
                .lpData = payload.data(),
            };

            // Allow the existing instance to gain foreground rights.
            DWORD processId = 0;
            if (GetWindowThreadProcessId(hwnd, &processId) && processId)
            {
                AllowSetForegroundWindow(processId);
            }

            if (SendMessageTimeoutW(hwnd, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds), SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 5000, nullptr))
            {
                // Agentmaster: the running app has handled the line; echo a dialog it opened for it (if it wrote one).
                if (const auto dialog = ::Agentmaster::HandoffReply::Read(reply))
                {
                    ::Agentmaster::DialogEcho::EchoForeignDialog(*dialog);
                }
                return {};
            }
        }

        Sleep(sleep);
    }

    return {};
}

// Agentmaster (PortableInstall.h): the unpackaged AppUserModelID an image at `exePath` runs under —
// the ONE formula HandleCommandlineArgs applies to our own image (branding + exe-path hash + user-SID
// hash; the same isolation the single-instance mutex uses), factored out so the portable installer
// can stamp the INSTALLED copy's Start-menu shortcut with the id THAT copy will actually use (a
// Start-menu .lnk carrying the AUMID is what routes an unpackaged app's toasts — see _setupAumid).
static std::wstring unpackagedAumidForImagePath(const std::wstring& exePath)
{
#if defined(WT_BRANDING_RELEASE)
    std::wstring aumid = L"Microsoft.WindowsTerminal";
#elif defined(WT_BRANDING_PREVIEW)
    std::wstring aumid = L"Microsoft.WindowsTerminalPreview";
#elif defined(WT_BRANDING_CANARY)
    std::wstring aumid = L"Microsoft.WindowsTerminalCanary";
#else
    std::wstring aumid = L"WindowsTerminalDev";
#endif
    {
        const auto hash = til::hash(exePath);
#ifdef _WIN64
        fmt::format_to(std::back_inserter(aumid), FMT_COMPILE(L".{:016x}"), hash);
#else
        fmt::format_to(std::back_inserter(aumid), FMT_COMPILE(L".{:08x}"), hash);
#endif
    }
    {
        wil::unique_handle processToken{ GetCurrentProcessToken() };
        const auto userTokenInfo{ wil::get_token_information<TOKEN_USER>(processToken.get()) };
        const auto sidLength{ GetLengthSid(userTokenInfo->User.Sid) };
        const auto hash{ til::hash(userTokenInfo->User.Sid, sidLength) };
#ifdef _WIN64
        fmt::format_to(std::back_inserter(aumid), FMT_COMPILE(L".{:016x}"), hash);
#else
        fmt::format_to(std::back_inserter(aumid), FMT_COMPILE(L".{:08x}"), hash);
#endif
    }
    return aumid;
}

static constexpr bool IsInputKey(WORD vkey) noexcept
{
    return vkey != VK_CONTROL &&
           vkey != VK_LCONTROL &&
           vkey != VK_RCONTROL &&
           vkey != VK_MENU &&
           vkey != VK_LMENU &&
           vkey != VK_RMENU &&
           vkey != VK_SHIFT &&
           vkey != VK_LSHIFT &&
           vkey != VK_RSHIFT &&
           vkey != VK_LWIN &&
           vkey != VK_RWIN &&
           vkey != VK_SNAPSHOT;
}

HWND WindowEmperor::GetMainWindow() const noexcept
{
    _assertIsMainThread();
    return _window.get();
}

AppHost* WindowEmperor::GetWindowById(uint64_t id) const noexcept
{
    _assertIsMainThread();

    for (const auto& window : _windows)
    {
        if (window->Logic().WindowProperties().WindowId() == id)
        {
            return window.get();
        }
    }
    return nullptr;
}

AppHost* WindowEmperor::GetWindowByName(std::wstring_view name) const noexcept
{
    _assertIsMainThread();

    for (const auto& window : _windows)
    {
        if (window->Logic().WindowProperties().WindowName() == name)
        {
            return window.get();
        }
    }
    return nullptr;
}

void WindowEmperor::CreateNewWindow(winrt::TerminalApp::WindowRequestedArgs args)
{
    _assertIsMainThread();

    uint64_t id = args.Id();
    bool needsNewId = id == 0;
    uint64_t newId = 0;

    for (const auto& host : _windows)
    {
        const auto existingId = host->Logic().WindowProperties().WindowId();
        newId = std::max(newId, existingId);
        needsNewId |= existingId == id;
    }

    if (needsNewId)
    {
        args.Id(newId + 1);
    }

    auto host = std::make_shared<AppHost>(this, _app.Logic(), std::move(args));
    host->Initialize();

    _windowCount += 1;
    _windows.emplace_back(std::move(host));

    if (_windowCount == 1)
    {
        // The first CoreWindow is created implicitly by XAML and parented to the
        // first XAML island. We parent it to our initial window for 2 reasons:
        // * On Windows 10 the CoreWindow will show up as a visible window on the taskbar
        //   due to a WinUI bug, and this will hide it, because our initial window is hidden.
        // * When we DestroyWindow() the island it will destroy the CoreWindow,
        //   and it's not possible to recreate it. That's also a WinUI bug.
        //
        // Note that this must be done after the first window (= first island) is created.
        if (const auto coreWindow = winrt::Windows::UI::Core::CoreWindow::GetForCurrentThread())
        {
            if (const auto interop = coreWindow.try_as<ICoreWindowInterop>())
            {
                HWND coreHandle = nullptr;
                if (SUCCEEDED(interop->get_WindowHandle(&coreHandle)) && coreHandle)
                {
                    SetParent(coreHandle, _window.get());
                }
            }
        }
    }
}

AppHost* WindowEmperor::_mostRecentWindow() const noexcept
{
    int64_t max = INT64_MIN;
    AppHost* mostRecent = nullptr;

    for (const auto& w : _windows)
    {
        const auto lastActivatedTime = w->GetLastActivatedTime();
        if (lastActivatedTime > max)
        {
            max = lastActivatedTime;
            mostRecent = w.get();
        }
    }

    return mostRecent;
}

// GH#20053: The shell resolves taskbar grouping identity as: per-window AUMID >
// per-process AUMID > auto-derived from exe path. Before we started setting a
// process AUMID, both the pinned .lnk and the process used auto-derived
// identity, so they matched. Now that we set an explicit AUMID, a pinned .lnk
// that predates the AUMID change has no AUMID and still uses auto-derived
// identity, causing a mismatch and a duplicate taskbar button.
//
// To fix this, we check if a pinned taskbar shortcut (.lnk) points to our exe.
// If it already carries our AUMID (or no pin exists), we set the process AUMID
// normally. If a pin exists WITHOUT our AUMID, we skip setting the process
// AUMID for THIS launch (both sides use auto-derived identity, so they match)
// and defer stamping the shortcut to process exit. On the next launch, the pin
// has our AUMID, so we set the process AUMID to match, and both agree.
//
// NOTE: On the first launch after pinning, the process AUMID is not set. If
// toast notifications are needed in the future, use
// ToastNotificationManager::CreateToastNotifier(aumid) with the AUMID string
// directly. That API does not depend on SetCurrentProcessExplicitAppUserModelID.
// A Start Menu shortcut with the AUMID (separate from the taskbar pin) is also
// required for toast routing; see
// https://learn.microsoft.com/windows/apps/develop/notifications/app-notifications/send-local-toast-other-apps
void WindowEmperor::_setupAumid(const std::wstring& aumid)
{
    const auto ourExePath = wil::GetModuleFileNameW<std::wstring>(nullptr);

    bool needsDeferredStamping = false;
    std::wstring pinnedLnkPath;

    const auto taskbarGlob = wil::ExpandEnvironmentStringsW<std::wstring>(
        LR"(%APPDATA%\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar\*.lnk)");

    WIN32_FIND_DATAW findData{};
    const wil::unique_hfind findHandle{ FindFirstFileExW(taskbarGlob.c_str(), FindExInfoBasic, &findData, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH) };
    if (findHandle)
    {
        const auto lastSlash = taskbarGlob.rfind(L'\\');
        const auto taskbarDir = taskbarGlob.substr(0, lastSlash + 1);

        do
        {
            const auto lnkPath = taskbarDir + findData.cFileName;

            wil::com_ptr<IShellLinkW> shellLink;
            if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shellLink))))
            {
                continue;
            }

            const auto persistFile = shellLink.try_query<IPersistFile>();
            if (!persistFile || FAILED(persistFile->Load(lnkPath.c_str(), STGM_READ)))
            {
                continue;
            }

            wchar_t targetPath[MAX_PATH]{};
            if (FAILED(shellLink->GetPath(targetPath, MAX_PATH, nullptr, SLGP_RAWPATH)))
            {
                continue;
            }

            if (til::compare_ordinal_insensitive(targetPath, ourExePath) != 0)
            {
                continue;
            }

            // Found a pin pointing to us. Assume it needs stamping unless
            // we confirm it already has our AUMID.
            pinnedLnkPath = lnkPath;
            needsDeferredStamping = true;

            if (const auto propertyStore = shellLink.try_query<IPropertyStore>())
            {
                wil::unique_prop_variant pv;
                if (SUCCEEDED(propertyStore->GetValue(PKEY_AppUserModel_ID, &pv)) &&
                    pv.vt == VT_LPWSTR && pv.pwszVal &&
                    aumid == pv.pwszVal)
                {
                    needsDeferredStamping = false;
                }
            }

            break;
        } while (FindNextFileW(findHandle.get(), &findData));
    }

    if (needsDeferredStamping)
    {
        // The pin exists but doesn't have our AUMID yet. Don't set the process
        // AUMID or stamp the shortcut now. Writing the shortcut causes the
        // shell to re-read it immediately, changing the pin's cached identity
        // mid-launch and creating a mismatch in the opposite direction. Instead,
        // stamp it at shutdown when the taskbar association no longer matters.
        _pendingAumidLnkPath = std::move(pinnedLnkPath);
        _pendingAumid = aumid;
    }
    else
    {
        LOG_IF_FAILED(SetCurrentProcessExplicitAppUserModelID(aumid.c_str()));
    }
}

void WindowEmperor::HandleCommandlineArgs(int nCmdShow)
{
    // Agentmaster ([startup] timing): time the exe-side launch prelude. We cannot WRITE a log line
    // until the profile is resolved (Rule #15 — resolving the active <profile> dir early just to find
    // the log file would cache it prematurely), so measure with stopwatches here and emit the lines
    // just after EnsureProfileResolvedAtStartup below. _amStart anchors the whole prelude; _amSw is
    // reused per later phase. (grep '[startup]' <profile>\hooks.log for the full launch timeline.)
    const auto _amStart = ::GetTickCount64();
    auto _amSw = _amStart;

    // Agentmaster (CmdPathLimit.h; doc/agentmaster/CMD_PATH_LIMIT.md — the Ctrl+G incident): FIRST, before anything
    // below can hand our environment on, bring THIS process's PATH back within cmd.exe's reach. Past 8191 chars
    // cmd.exe resolves NO command at all, which is how a user PATH bloated with dead entries turned Claude Code's
    // Ctrl+G (`cmd /d /s /c "<EDITOR> ..."`) into "Edit quit unexpectedly (exit code 1)" in every tab. It has to be
    // this early because everything downstream COPIES the block: the portable uninstaller's .cmd launcher (just
    // below), the single-instance handoff (serializes it to the running instance for the new window's tabs), the
    // updater's am-update.cmd (bare `powershell`), and the Emperor's startup snapshot every restored window's `+`
    // tabs start from; managed sessions inherit the live block. A healthy PATH is left byte-identical, and the
    // persistent (registry) PATH is never touched. Rule #15 forbids a log line before the profile resolves, so
    // the outcome (or the failure) is stashed here and logged right after EnsureProfileResolvedAtStartup.
    ::Agentmaster::PathLimit::PathCompaction pathCompaction;
    std::wstring pathCompactionError;
    try
    {
        pathCompaction = ::Agentmaster::PathLimit::CompactProcessPathIfOverlong();
    }
    catch (const std::exception& e)
    {
        // Contained on purpose: the guard is a repair, never a reason not to start — an un-compacted PATH is the
        // status quo. The only realistic throw is bad_alloc; its what() text is ASCII, so a per-byte widen is exact
        // (explicit casts: no sign-extension of a stray high byte, and no implicit-conversion warning under /WX).
        for (const char ch : std::string_view{ e.what() })
        {
            pathCompactionError.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
        }
    }
    catch (...)
    {
        // Same containment for a non-std throw; the description is all that is knowable here (no VEH ring in the EXE).
        pathCompactionError = L"unknown exception";
    }

    // When running without package identity, set an explicit AppUserModelID so
    // that toast notifications (and other shell features like taskbar grouping)
    // work correctly. We include...
    // - a hash of the executable path
    // - a hash of the user SID
    // This prevents crosstalk between different portable/unpackaged installations.
    // The same isolation strategy is used for the single-instance mutex below.
    std::wstring unpackagedAumid;

    std::wstring windowClassName;
    windowClassName.reserve(64); // "Windows Terminal Preview Admin 0123456789012345 0123456789012345"
#if defined(WT_BRANDING_RELEASE)
    windowClassName.append(L"Windows Terminal");
    unpackagedAumid = L"Microsoft.WindowsTerminal";
#elif defined(WT_BRANDING_PREVIEW)
    windowClassName.append(L"Windows Terminal Preview");
    unpackagedAumid = L"Microsoft.WindowsTerminalPreview";
#elif defined(WT_BRANDING_CANARY)
    windowClassName.append(L"Windows Terminal Canary");
    unpackagedAumid = L"Microsoft.WindowsTerminalCanary";
#else
    windowClassName.append(L"Windows Terminal Dev");
    unpackagedAumid = L"WindowsTerminalDev";
#endif
    // Agentmaster (one live instance per profile; InstanceGuard.h): where the branding ends — the place " Admin" goes for an
    // elevated process. A launch that loses its profile to this install's instance at the OTHER elevation finds that instance's
    // Emperor window by the class name with the segment toggled there (ElevationVariantClassName), to bring it forward.
    const size_t amBrandingEnd = windowClassName.size();
    if (Utils::IsRunningElevated())
    {
        windowClassName.append(L" Admin");
    }
    // Agentmaster: windowClassName seeds BOTH the single-instance mutex (CreateMutexW below) and the
    // FindWindowW handoff target. Upstream derives it from WT_BRANDING only, which is package-BLIND —
    // so our Agentmaster build (Dev branding) would share ONE single-instance identity with the real
    // WindowsTerminalDev and hand its commandline off to that app (defeating the distinct package
    // identity we rely on to coexist). Append the package family name (unique per package) so the
    // mutex/class are ours alone. Unpackaged builds already disambiguate via the exe-path hash below.
    if (IsPackaged())
    {
        UINT32 pfnLength = 0;
        if (GetCurrentPackageFamilyName(&pfnLength, nullptr) == ERROR_INSUFFICIENT_BUFFER && pfnLength > 1)
        {
            std::wstring pfn(pfnLength, L'\0');
            if (GetCurrentPackageFamilyName(&pfnLength, pfn.data()) == ERROR_SUCCESS)
            {
                pfn.resize(pfnLength > 0 ? pfnLength - 1 : 0); // drop the trailing NUL
                windowClassName.push_back(L' ');
                windowClassName.append(pfn);
            }
        }
    }
    if (!IsPackaged())
    {
        const auto path = wil::QueryFullProcessImageNameW<std::wstring>();
        const auto hash = til::hash(path);
#ifdef _WIN64
        fmt::format_to(std::back_inserter(windowClassName), FMT_COMPILE(L" {:016x}"), hash);
#else
        fmt::format_to(std::back_inserter(windowClassName), FMT_COMPILE(L" {:08x}"), hash);
#endif
        // Agentmaster: the AUMID's own path + SID hashes ride the shared formula
        // (unpackagedAumidForImagePath) so the portable installer stamps identical ids.
        unpackagedAumid = unpackagedAumidForImagePath(path);
    }

    {
        wil::unique_handle processToken{ GetCurrentProcessToken() };
        const auto userTokenInfo{ wil::get_token_information<TOKEN_USER>(processToken.get()) };
        const auto sidLength{ GetLengthSid(userTokenInfo->User.Sid) };
        const auto hash{ til::hash(userTokenInfo->User.Sid, sidLength) };
#ifdef _WIN64
        fmt::format_to(std::back_inserter(windowClassName), FMT_COMPILE(L" {:016x}"), hash);
#else
        fmt::format_to(std::back_inserter(windowClassName), FMT_COMPILE(L" {:08x}"), hash);
#endif
        if (!IsPackaged())
        {
            // Agentmaster (PortableInstall.h): a user's OWN install, next to an install for all users, moves the
            // user's taskbar pins of the shared copy to itself — stamped with this AUMID, so the _setupAumid scan
            // below finds the pin already matching and the window groups under it. A no-op for every other copy.
            ::Agentmaster::PortableInstall::RepointSharedCopyTaskbarPins(unpackagedAumid);
            _setupAumid(unpackagedAumid);
        }
    }

    // Agentmaster (one live instance per profile; InstanceGuard.h, PROFILES.md §2e): this install's Emperor class at the OTHER
    // elevation, computed now that the whole name is built. The single-instance handoff below never crosses elevations (Windows
    // refuses a normal process's message to an administrator window), so an instance with the other rights is met only at the
    // profile's guard further down — and a launch that loses there brings that instance's window forward by this name.
    const std::wstring amOtherElevationClass = ::Agentmaster::InstanceGuard::ElevationVariantClassName(windowClassName, amBrandingEnd, Utils::IsRunningElevated());

    // Agentmaster (PortableInstall.h): `Agentmaster.exe --uninstall-portable` — the Apps & Features
    // UninstallString of an INSTALLED PORTABLE copy (and the cog's Uninstall button). Handled BEFORE
    // the single-instance handoff below: a running instance would otherwise receive the flag as a
    // commandline it can't parse. Confirms, launches the detached uninstaller, and exits WITHOUT
    // starting the app (or exits on Cancel) — never a window.
    if (::Agentmaster::PortableInstall::HandleUninstallFlagAtStartup())
    {
        TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
        __assume(false);
    }

    // Agentmaster (PortableInstall.h): `Agentmaster.exe --register-user` — the command Windows' Active Setup runs
    // once for each user at their next sign-in after an install for ALL users: it gives that user their own
    // "Agentmaster" desktop and Start-menu icons for the shared copy (stamped with the AUMID this copy runs under for
    // them) and exits. Like the uninstall flag, handled BEFORE the single-instance handoff: it must never reach a
    // running instance as a command line, and it never starts the app.
    if (::Agentmaster::PortableInstall::HandleRegisterUserFlagAtStartup([](const std::wstring& exe) { return unpackagedAumidForImagePath(exe); }))
    {
        TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
        __assume(false);
    }

    // Windows Terminal is a single-instance application. Either acquire ownership
    // over the mutex, or hand off the command line to the existing instance.
    const auto mutex = acquireMutexOrAttemptHandoff(windowClassName.c_str(), nCmdShow);
    if (!mutex)
    {
        // The command line has been handed off. We can now exit.
        // We do it with TerminateProcess() primarily to avoid WinUI shutdown issues.
        TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
        __assume(false);
    }

    // Agentmaster: WE are the one instance — resolve the per-install state PROFILE before
    // ANYTHING reads or writes persisted state: Terminal's own settings/state (ReloadSettings
    // below routes through GetBaseSettingsPath's AGENTMASTER_PROFILE redirect), the reopen
    // scan further down, and — much later — the engine's AgentmasterStateDir(). An INSTALLED
    // copy's first launch (no saved choice) AUTO-SELECTS the per-identity default profile
    // (release → Default ~/.agentmaster, dev → Development ~/.agentmaster-dev) and persists
    // it WITHOUT prompting; a PORTABLE copy's first launch (`.portable` marker, no exe-side
    // `profile.path` pointer yet) instead PROMPTS (Portable <exedir>\profile / Default /
    // Development / Browse…) and remembers the answer next to the exe. The `embedding` flag
    // suppresses that portable prompt (falls to the self-contained <exedir>\profile,
    // un-persisted, so the next interactive launch asks). Everyone changes it later from the
    // cog's "Change profile folder…". A false return means the profile is live in ANOTHER
    // instance — in any Windows session, with any rights (an instance started as administrator,
    // release+dev pointed at one folder): this launch exits, interactive or not, before any state
    // is touched (one live instance per profile, the later launch exits: PROFILES.md §2e).
    {
        const std::wstring_view cmdline{ GetCommandLineW() };
        const bool embedding = cmdline.find(L"-Embedding") != std::wstring_view::npos;

        // Agentmaster (PortableInstall.h): a PORTABLE copy's very first launch — BEFORE the profile
        // resolves, i.e. before ANY file is written — asks "Where should Agentmaster live?": install to
        // the user folder (~/.agentmaster\bin) / a picked folder / here, keep it portable, or ask
        // later. An install copies + registers (shortcuts, right-click menu, Apps & Features, PATH)
        // and RELAUNCHES the installed copy — this process then exits like the handoff above; a
        // launcher-stub unzip (already installed elsewhere) hands off the same way. "Ask me later"
        // persists nothing and ALSO defers the §2a profile picker (one "later" for every first-launch
        // question); a `-Embedding` activation never prompts. Non-portable / already-decided copies
        // pass straight through. The AUMID lambda lets the installer stamp the installed copy's
        // Start-menu shortcut with the id that copy will run under (toast routing).
        bool deferPortablePicker = false;
        switch (::Agentmaster::PortableInstall::EnsureInstallDecidedAtStartup(!embedding, [](const std::wstring& exe) { return unpackagedAumidForImagePath(exe); }))
        {
        case ::Agentmaster::PortableInstall::StartupAction::Exit:
            TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
            __assume(false);
        case ::Agentmaster::PortableInstall::StartupAction::ContinueDeferProfile:
            deferPortablePicker = true;
            break;
        default:
            break;
        }

        if (!::Agentmaster::Profiles::EnsureProfileResolvedAtStartup(!embedding, deferPortablePicker))
        {
            // Agentmaster (one live instance per profile, machine-wide — the 2026-11-23 duplicate workspaces; PROFILES.md §2e):
            // another live instance holds this profile, so THIS launch exits before touching any state. A notification click on
            // an instance with administrator rights lands here (Windows starts a normal-rights copy for it), as does a Start-menu
            // click while that instance runs, or a release and a dev install pointed at one folder. On the way out: bring the
            // running instance forward (the visible answer to the click), say why in the shared hooks.log (the profile was
            // exported before the guard, so Startup::Note writes where the running instance logs), and — an interactive launch
            // whose holder could not be shown — say so in a box, or the click would seem to do nothing. A COM launch never shows
            // the box: nobody watches it.
            const bool toastClick = cmdline.find(L"-ToastActivated") != std::wstring_view::npos;
            const auto launchKind = toastClick ? ::Agentmaster::InstanceGuard::LaunchKind::ToastClick :
                                                 (embedding ? ::Agentmaster::InstanceGuard::LaunchKind::Embedding : ::Agentmaster::InstanceGuard::LaunchKind::Normal);
            const auto surfaced = ::Agentmaster::InstanceGuard::BringProfileHolderForward(amOtherElevationClass);
            // Built with the log line, inside its catch: the box itself (DialogEcho's MessageBoxW) never throws.
            std::wstring heldNotice;
            try
            {
                const auto& heldDir = ::Agentmaster::Profiles::ResolveProfileDir();
                ::Agentmaster::Startup::Note(::Agentmaster::InstanceGuard::DescribeHeldProfileExit(heldDir, launchKind, Utils::IsRunningElevated(), surfaced));
                if (!embedding && !surfaced.window)
                {
                    heldNotice = ::Agentmaster::InstanceGuard::HeldProfileNoticeText(heldDir);
                }
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE (Rule #18's logging-path exemption): only the log line's and the notice's own allocations can
                // throw here (bad_alloc), and the logger that would report it needs the same allocation. Degradation: the
                // [instance] line or the box is missing; the launch still exits below, which is all that matters for the profile.
            }
            if (!heldNotice.empty())
            {
                // Echoed to the console of a command that started this launch (DialogEcho.h, CLI.md §2b).
                ::Agentmaster::DialogEcho::ShowMessageBox(nullptr, heldNotice.c_str(), L"Agentmaster is already running", MB_OK | MB_ICONINFORMATION);
            }
            TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
            __assume(false);
        }
    }

    // Agentmaster (Enable Debug Mode; ProfileBootstrap.h): with the profile resolved — and BEFORE engine
    // init or any UI reads IsDebugPackage() — apply the persisted "Enable Debug Mode" setting (the
    // Settings cog's About toggle). It is the durable twin of the --debug / AGENTMASTER_DEBUG launch flag:
    // when settings.json turns it on, this forces the escape hatch that DEBUG-ONLY features read (none
    // today: the Prompt Queue Runner needed it until 2026-10-09). A no-op when off / on first launch (no
    // settings.json yet). The latch is MODULE-local (one copy per linked binary — an inline header
    // function's static never crosses the DLL boundary), so this call alone once enabled debug in the EXE
    // ONLY while TerminalApp.dll — then the home of the scheduler gate and of every UI gate — still read
    // false ("did not get enabled across the entire app"): the apply therefore ALSO exports
    // AGENTMASTER_DEBUG=1 into the process env block (the AGENTMASTER_PROFILE propagation idiom), which
    // every other module's IsDebugPackage() first-use scan reads; Engine.cpp re-applies as a belt. The
    // export can reach child shells like a user-set AGENTMASTER_DEBUG would — accepted: WT's env
    // regeneration drops it for tab children, and a same-profile relaunch re-derives from settings.json.
    ::Agentmaster::Profiles::ApplyPersistedDebugMode();

    // Agentmaster (PortableInstall.h): an INSTALLED portable copy re-stamps its Apps & Features entry
    // (DisplayVersion / InstallLocation) + right-click verbs when they drifted — the in-place zip
    // update swaps the binaries but knows nothing of the registration. Registry reads only, unless
    // something changed; a non-installed copy returns at once.
    ::Agentmaster::PortableInstall::RefreshInstalledRegistration();

    // Agentmaster (CmdPathLimit.h): the profile is resolved, so the first-thing PATH guard's outcome can be recorded
    // now — one `[path-guard]` line, and only when it ACTED, FAILED, or met a PATH it could not bring under cmd.exe's
    // limit (a healthy launch logs nothing). The line names the dropped entries' tail, i.e. the likely polluter.
    try
    {
        if (!pathCompactionError.empty())
        {
            ::Agentmaster::Startup::Note(L"[path-guard] PATH compaction FAILED (" + pathCompactionError + L") \x2014 PATH left untouched");
        }
        else if (pathCompaction.changed || pathCompaction.stillOverCmdLimit)
        {
            ::Agentmaster::Startup::Note(L"[path-guard] " + ::Agentmaster::PathLimit::DescribePathCompaction(pathCompaction));
        }
    }
    catch (...)
    {
        // ⚠ DELIBERATELY BARE (Rule #18's logging-path exemption): this catch guards the construction of the log
        // line itself — only bad_alloc can land here, and the very logger that would report it needs the same
        // allocation. Degradation: the [path-guard] line is missing; the compaction already happened (or not) above.
    }

    // Agentmaster (ProfileBootstrap.h StartupProfileNote; PROFILES.md §2d): the bootstrap ran before the profile — the
    // log's home — existed, so what it has to say is logged here: today, a profile map (~\.agentmaster.profiles) that
    // could not be read, which made this run open the default profile without changing any saved choice.
    try
    {
        if (const auto& profileNote = ::Agentmaster::Profiles::StartupProfileNote(); !profileNote.empty())
        {
            ::Agentmaster::Startup::Note(profileNote);
        }
    }
    catch (...)
    {
        // ⚠ DELIBERATELY BARE (Rule #18's logging-path exemption): only the log line's own copy (bad_alloc) can throw
        // here, and the logger that would report it needs the same allocation. Degradation: the [profile] line is missing;
        // the resolution itself already happened.
    }

    // Agentmaster (one live instance per profile; InstanceGuard.h ElevatedStartNote): an instance that runs WITH ADMINISTRATOR
    // RIGHTS says so once, right after the profile resolved (Rule #15: no line before it). It is the first thing to look for when
    // notification clicks "do nothing" or Open in Agentmaster only raises the window: those launches run with normal rights, so
    // they exit at the profile's guard and cannot hand their command line to this instance (the 2026-11-23 investigation had to
    // read the process token to learn it).
    if (Utils::IsRunningElevated())
    {
        try
        {
            ::Agentmaster::Startup::Note(::Agentmaster::InstanceGuard::ElevatedStartNote());
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (Rule #18's logging-path exemption): only the line's own allocation (bad_alloc) can throw, and
            // the logger that would report it needs the same allocation. Degradation: the elevation line is missing; nothing else.
        }
    }

    // Agentmaster (StateBackups.h; PERSISTENCE.md §17): THE VERSION-CHANGE SNAPSHOT. With the profile resolved and BEFORE
    // anything of this run writes a state file — the update prompt's postpone (settings.json), Windows Terminal's settings
    // load inside App{} (terminal\), the engine's seeders and repair, the first window's restore — a run of a DIFFERENT build
    // than the one that ran last (<profile>\last-run.json; none recorded counts as different) copies every state file into
    // <profile>\backups\<stamp> <from> to <to>\ with a README, so whatever this build's migrations do to the files can be
    // undone by copying them back. The session store is copied by a background thread (thousands of small files); the rest
    // takes milliseconds. Outside the startup watchdog's window below, so a slow disk can never turn it into a kill.
    try
    {
        const ULONGLONG snapshotStart = ::GetTickCount64();
        if (const auto snapshotLine = ::Agentmaster::StateBackups::SnapshotOnVersionChange(::Agentmaster::Profiles::ResolveProfileDir()); !snapshotLine.empty())
        {
            ::Agentmaster::Startup::Note(snapshotLine);
            ::Agentmaster::Startup::Phase(L"version-change state snapshot", ::GetTickCount64() - snapshotStart);
        }
    }
    catch (...)
    {
        // ⚠ DELIBERATELY BARE (Rule #18's logging-path exemption): SnapshotOnVersionChange never throws, so only the log
        // line's own copy (bad_alloc) can land here, and the logger that would report it needs the same allocation.
        // Degradation: the [migrate] line is missing; the snapshot (or its failure) already happened.
    }

    // Agentmaster ([startup] timing): the profile is resolved — safe to log now. This anchors the
    // exe prelude (single-instance handoff + profile resolution) since process creation; the dll-side
    // _OnFirstLayout lines (later, larger +Nms) continue the same timeline in the same hooks.log.
    ::Agentmaster::Startup::Phase(L"exe prelude (single-instance + profile-resolve)", ::GetTickCount64() - _amStart);
    _amSw = ::GetTickCount64();

    // Agentmaster (updater; Updater.h): with the profile resolved, check GitHub for a newer release
    // and prompt (Update now / Postpone 3·7·30 days / Skip this version / Not now) BEFORE the window-
    // restoration prompt further down — the requested ordering ("ask before the windows restoration
    // prompts"). On "Update now" the embedded am-update.cmd installer is launched detached and we exit
    // (exactly like the single-instance handoff above) so the package isn't in use while it upgrades +
    // relaunches. The check is gated to the published RELEASE install, bounded by a short network
    // timeout, and skipped while postponed — so it can never wedge or nag a normal launch. A `-Embedding`
    // (defterm) activation has no console/UI surface to update through, so skip it there too.
    {
        const std::wstring_view cmdline{ GetCommandLineW() };
        const bool embedding = cmdline.find(L"-Embedding") != std::wstring_view::npos;
        // Agentmaster (Updater.h RunningStampKeeper; UPDATER.md "Quiet after a restart"): when Agentmaster last ran on this
        // profile. Read HERE, before anything of this run writes the stamp — BeginRun reads the previous run's copy and
        // only then writes this run's — and handed to the startup check, which offers no update to a launch within 20
        // minutes of it (a restart, a swap, a crash's relaunch). Only where Updater::KeepsRunningStamp says so: the updater's
        // channel, and a release package registered from a layout folder (off the channel, but its startup line says how the
        // previous run ended — a crash, a kill or a swap's stop — Updater::UpdaterOffStartupLine). An `-Embedding` launch is
        // stamped too: it is a run of the app, so a launch right after it is a restart as well.
        ::Agentmaster::Updater::RunningStamp lastRun;
        if (::Agentmaster::Updater::KeepsRunningStamp())
        {
            lastRun = g_amRunningStamp.BeginRun(::Agentmaster::Profiles::ResolveProfileDir(), ::Agentmaster::Updater::NowUnixMs());
        }
        if (!embedding && ::Agentmaster::Updater::RunStartupUpdateCheck(nullptr, lastRun))
        {
            TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
            __assume(false);
        }
    }
    ::Agentmaster::Startup::Phase(L"update-check", ::GetTickCount64() - _amSw);

    // Agentmaster (StartupGuard.h; doc/agentmaster/STARTUP_GUARD.md — the 2026-09-30 startup deadlock): `App{}` spawns
    // XAML's GPU thread, which loads the display driver, and NVIDIA's NvMemMapStoragex.dll calls SHGetKnownFolderPath from
    // its DLL init (loader held) — while ReloadSettings' PowerShell profile generator performs the process's FIRST
    // known-folder lookup (definition-cache lock held, then needing the loader for a delay-loaded import). ABBA: no
    // window, forever, and every re-launch silently fails the single-instance handoff. So, in this order:
    //   1. the WATCHDOG arms over this whole UI-free phase (normally ~0.3 s), so any hang here — this one or an unknown
    //      future one — logs [startup-hang] and frees the mutex instead of leaving a zombie (one-shot per episode: its
    //      marker makes the next launch wait without a deadline, so a legitimately slow box is never locked out);
    //   2. the known-folder PRE-WARM runs on this thread while NO other thread is loading DLLs, so every later lookup —
    //      ours or the driver's — hits a warm cache and never needs the loader while holding the cache lock.
    // Nothing inside the armed window writes the log: the prewarm result is logged after Disarm().
    const std::filesystem::path _amProfileDir{ ::Agentmaster::Profiles::ResolveProfileDir() };
    ::Agentmaster::StartupGuard::PrewarmResult _amPrewarm;
    bool _amStartupDisarmedInTime = false;
    {
        // RAII: an exception out of App{} / ReloadSettings disarms + joins in the destructor and propagates unchanged.
        ::Agentmaster::StartupGuard::HangWatchdog startupHangWatchdog{ L"known-folder prewarm + App{} + ReloadSettings",
                                                                       ::Agentmaster::StartupGuard::kStartupHangTimeoutMs,
                                                                       _amProfileDir };
        _amPrewarm = ::Agentmaster::StartupGuard::PrewarmKnownFolders();

        _amSw = ::GetTickCount64();
        _app = winrt::TerminalApp::App{};
        _app.Logic().ReloadSettings();
        _amStartupDisarmedInTime = startupHangWatchdog.Disarm();
    }
    ::Agentmaster::Startup::Phase(::Agentmaster::StartupGuard::DescribePrewarm(_amPrewarm), _amPrewarm.elapsedMs);
    ::Agentmaster::Startup::Phase(L"App{} + ReloadSettings (WT settings parse)", ::GetTickCount64() - _amSw);
    // A launch that got through in time after one the watchdog killed: clear the marker (restoring the deadline for the
    // next launch) and say so, which closes the [startup-hang] episode in hooks.log.
    if (_amStartupDisarmedInTime && ::Agentmaster::StartupGuard::ClearHangMarker(_amProfileDir))
    {
        ::Agentmaster::Startup::Note(L"[startup-hang] recovered: the previous launch was terminated by the startup watchdog; this one got through normally (marker cleared)");
    }

    _amSw = ::GetTickCount64();
    _createMessageWindow(windowClassName.c_str());
    _setupGlobalHotkeys();
    _checkWindowsForNotificationIcon();
    _setupSessionPersistence(_app.Logic().Settings().GlobalSettings().ShouldUsePersistedLayout());
    _setupUpdateAutocheck(); // Agentmaster: the hourly in-app update autocheck (twin of the startup check above)
    ::Agentmaster::Startup::Phase(L"window-setup (msg-window/hotkeys/notify-icon/persistence)", ::GetTickCount64() - _amSw);

    // When the settings change, we'll want to update our global hotkeys
    // and our notification icon based on the new settings.
    _app.Logic().SettingsChanged([this](auto&&, const TerminalApp::SettingsLoadEventArgs& args) {
        if (SUCCEEDED(args.Result()))
        {
            _assertIsMainThread();
            _setupGlobalHotkeys();
            _checkWindowsForNotificationIcon();
            _setupSessionPersistence(args.NewSettings().GlobalSettings().ShouldUsePersistedLayout());
        }
    });

    {
        const wil::unique_environstrings_ptr envMem{ GetEnvironmentStringsW() };
        const auto env = stringFromDoubleNullTerminated(envMem.get());
        const auto cwd = wil::GetCurrentDirectoryW<std::wstring>();
        const auto showCmd = gsl::narrow_cast<uint32_t>(nCmdShow);

        // Restore persisted windows.
        const auto state = ApplicationState::SharedInstance();
        const auto layouts = state.PersistedWindowLayouts();
        if (layouts && layouts.Size() > 0)
        {
            _needsPersistenceCleanup = true;

            uint32_t startIdx = 0;
            for (const auto layout : layouts)
            {
                hstring args[] = { L"wt", L"-w", L"new", L"-s", winrt::to_hstring(startIdx) };
                _dispatchCommandlineCommon(args, cwd, env, showCmd);
                startIdx += 1;
            }
        }

        // Agentmaster (M10 Increment 3; PERSISTENCE.md §13.5): reopen our per-window records.
        // WT's PersistedWindowLayouts loop (above) is empty in our DefaultProfile mode, so we mirror
        // it for windows/<id>.json. The reopen set is NOT "every record ever" — it is the OPEN-AT-EXIT
        // set: the windowIds the running app last wrote to open-windows.json (a window you closed
        // mid-session was pruned from it and is NOT re-offered; the Manager's "Reopen Windows" button
        // brings any record back later). The Emperor links TerminalApp.dll (not the TerminalAppLib
        // static lib), so it scans + parses here: build the canonical sorted record list (must match
        // ::Agentmaster::LoadWindowRecords' sort-by-filename so the index agrees), read the manifest,
        // and dispatch one window per open-at-exit record with `-s <idx>` -> TerminalWindow resolves
        // records[idx] for geometry and TerminalPage claims it by id, so geometry + lens agree. The
        // trailing `_windows.empty()` guard below suppresses the extra default window on a bare launch.
        if (_app.Logic().Settings().GlobalSettings().FirstWindowPreference() == FirstWindowPreference::DefaultProfile)
        {
            const auto _amScanSw = ::GetTickCount64();
            std::vector<uint32_t> reopenIdx;
            try
            {
                // The ACTIVE PROFILE dir (resolved + exported by the bootstrap above) — the same
                // dir TerminalApp.dll's AgentmasterStateDir()/LoadWindowRecords read, so the
                // `-s <idx>` indices agree across the exe/dll boundary.
                const std::filesystem::path stateDir{ ::Agentmaster::Profiles::ResolveProfileDir() };
                {
                    const std::filesystem::path windowsDir = stateDir / L"windows";

                    // Canonical sorted record ids (filename stems). Sort by filename, identical to
                    // LoadWindowRecords, so a record's index here == its index there == its `-s <idx>`.
                    std::vector<std::wstring> ids;
                    if (std::filesystem::exists(windowsDir))
                    {
                        std::vector<std::filesystem::path> files;
                        for (const auto& entry : std::filesystem::directory_iterator{ windowsDir })
                        {
                            if (entry.is_regular_file() && entry.path().extension() == L".json")
                            {
                                files.push_back(entry.path());
                            }
                        }
                        std::sort(files.begin(), files.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
                            return a.filename().wstring() < b.filename().wstring();
                        });
                        for (const auto& f : files)
                        {
                            ids.push_back(f.stem().wstring());
                        }
                    }

                    // The open-at-exit set from open-windows.json. It's our own JSON; rather than link a
                    // parser, extract the braced "{guid}" tokens — the keys ("version"/"open") aren't
                    // braced, so they're excluded. The file is ASCII (GUIDs + JSON punctuation), so a
                    // byte scan widened to wide chars is exact.
                    std::unordered_set<std::wstring> openIds;
                    {
                        std::ifstream in{ stateDir / L"open-windows.json", std::ios::binary };
                        if (in)
                        {
                            const std::string bytes{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
                            for (size_t i = 0; i < bytes.size();)
                            {
                                if (bytes[i] == '"')
                                {
                                    const size_t start = ++i;
                                    while (i < bytes.size() && bytes[i] != '"')
                                    {
                                        ++i;
                                    }
                                    const std::string tok = bytes.substr(start, i - start);
                                    if (!tok.empty() && tok.front() == '{')
                                    {
                                        openIds.insert(std::wstring{ tok.begin(), tok.end() });
                                    }
                                    if (i < bytes.size())
                                    {
                                        ++i; // step past the closing quote
                                    }
                                }
                                else
                                {
                                    ++i;
                                }
                            }
                        }
                    }

                    // Intersect records with the open-at-exit set. A missing/empty manifest (first run
                    // on this build, or a corrupt read) falls back to ALL records — graceful migration,
                    // and the prompt still gates a multi-window reopen. skip-empty guarantees a present
                    // manifest is never legitimately empty, so empty == absent here.
                    for (uint32_t i = 0; i < ids.size(); ++i)
                    {
                        if (openIds.empty() || openIds.count(ids[i]) > 0)
                        {
                            reopenIdx.push_back(i);
                        }
                    }
                }
            }
            CATCH_LOG();
            ::Agentmaster::Startup::Phase(L"reopen-scan (windows/*.json + open-windows manifest)", ::GetTickCount64() - _amScanSw);

            // Reopening MULTIPLE windows warrants a heads-up (the user asked for a "prompted warning to
            // decide"); a lone window restores silently (it's just remembering where it was). On "No" we
            // dispatch nothing -> the _windows.empty() guard opens one default window, and the Manager's
            // "Reopen Windows" recover button can bring the rest back.
            // Agentmaster (PERSISTENCE.md §18): the question is a task dialog with a "Remember my choice" check box, and a
            // remembered answer — ticked there, or picked in the cog (Settings → Behavior → Startup:
            // AppSettings::reopenWindowsAtStart) — answers it without a dialog at every later start. The question, its
            // TOPMOST + foreground handling (load-bearing: the 2026-07-03 "dev is not launching" stall), its message-box
            // fallback, the settings.json read and write and the "[reopen]" log line all live in ReopenWindowsPrompt.h; the
            // profile dir is the one the scan above read, so the remembered choice belongs to the same profile.
            const bool doRestore = ::Agentmaster::ReopenPrompt::DecideReopenAtStartup(::Agentmaster::Profiles::ResolveProfileDir(), reopenIdx.size());

            if (doRestore)
            {
                for (const auto idx : reopenIdx)
                {
                    hstring restoreArgs[] = { L"wt", L"-w", L"new", L"-s", winrt::to_hstring(idx) };
                    _dispatchCommandlineCommon(restoreArgs, cwd, env, showCmd);
                }
            }
        }

        auto args = commandlineToArgArray(GetCommandLineW());

        // Agentmaster (System notifications; NOTIFICATIONS.md §4a): a COLD-START toast activation.
        // When NO instance is running, a toast click makes the SCM launch the ExeServer our manifests
        // register for the toast-activator CLSID: `Agentmaster.exe -ToastActivated -Embedding`
        // (our chosen Arguments + the -Embedding COM appends). Neither token is a WT commandline —
        // parsing them would fail, and falling into the -Embedding (defterm) branch below would leave
        // the click with NO window at all. So strip the pair and continue as a PLAIN NO-ARG LAUNCH:
        // the workspace restores exactly as it would from the Start menu (the reopen dispatch above
        // has already run, so `_windows` may be populated and no extra window is created), and the
        // activation still pending in the SCM completes into the class object the engine registers at
        // init — jumping to the clicked session on top of the restored workspace. A RUNNING instance
        // never gets here: its class object is already registered, so the shell hands the click
        // straight to it in-process (that is what keeps a click from ever opening a stray window).
        if (std::find(args.begin(), args.end(), winrt::hstring{ L"-ToastActivated" }) != args.end())
        {
            std::erase_if(args, [](const winrt::hstring& a) { return a == L"-ToastActivated" || a == L"-Embedding"; });
        }

        if (args.size() == 2 && args[1] == L"-Embedding")
        {
            // We were launched for ConPTY handoff. We have no windows and also don't want to exit.
            //
            // TODO: Here we could start a timer and exit after, say, 5 seconds
            // if no windows are created. But that's a minor concern.
        }
        else
        {
            // Create another window if needed: There aren't any yet, OR we got an explicit command line.
            if (_windows.empty() || args.size() != 1)
            {
                _dispatchCommandlineCommon(args, cwd, env, showCmd);
            }

            // If we created no windows, e.g. because the args are "/?" we can just exit now.
            _postQuitMessageIfNeeded();
        }
    }

    // ALWAYS change the _real_ CWD of the Terminal to system32,
    // so that we don't lock the directory we were spawned in.
    if (std::wstring system32; SUCCEEDED_LOG(wil::GetSystemDirectoryW(system32)))
    {
        LOG_IF_WIN32_BOOL_FALSE(SetCurrentDirectoryW(system32.c_str()));
    }

    {
        TerminalConnection::ConptyConnection::NewConnection([this](TerminalConnection::ConptyConnection conn) {
            TerminalApp::CommandlineArgs args;
            args.ShowWindowCommand(conn.ShowWindow());
            args.Connection(std::move(conn));
            _dispatchCommandline(std::move(args));
            _summonWindow(SummonWindowSelectionArgs{
                .SummonBehavior = nullptr,
            });
        });
        TerminalConnection::ConptyConnection::StartInboundListener();
    }

    // Agentmaster ([startup] timing): the exe-side prelude is done; from here the message pump lays
    // out each window, where the dll-side _OnFirstLayout [startup] lines take over. This +Nms anchor
    // is the exe→dll handoff point — compare it to a window's "first-layout TOTAL" to split launch
    // time into exe-prelude (incl. window dispatch) vs. per-window setup.
    ::Agentmaster::Startup::Mark(L"exe prelude done — entering message loop");

    // Agentmaster (CallerSink.h; doc/agentmaster/CLI.md §2b): the command that started this process is answered — its
    // windows are dispatched, every startup prompt was asked. Release its console / pipe now (or, while an echoed dialog
    // still waits on another thread, the moment it is answered), so a caller reading the pipe to its end (bash `$(...)`,
    // Claude Code's Bash tool) is not held for the app's whole life, and nothing later prints into a stranger's console.
    ::Agentmaster::CallerSink::RequestRelease();

    // Agentmaster (splash): start the lightweight loading window NOW — deliberately AFTER every modal
    // launch prompt (the update dialog + the "reopen N windows?" MessageBox), so a TOPMOST splash can
    // never cover one. The heavy work (window layout + session/window restore) all happens from here in
    // the pump, so this still covers it. The splash runs on its OWN thread (it keeps animating while the
    // UI thread is blocked in restore), self-suppresses on a fast launch (a pre-show delay), and is
    // dismissed by the first window's _OnFirstLayout (Splash::SignalReady). Skip a -Embedding/defterm
    // activation — it has no user-facing surface.
    if (std::wstring_view{ GetCommandLineW() }.find(L"-Embedding") == std::wstring_view::npos)
    {
        ::Agentmaster::Splash::Show();
        ::Agentmaster::Splash::SetStatus(L"Restoring your sessions...");
    }

    // Main message loop. It pumps all windows.
    bool loggedInteraction = false;
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        // This is `if (WM_KEYDOWN || WM_KEYUP || WM_SYSKEYDOWN || WM_SYSKEYUP)`.
        // It really doesn't need to be written that obtuse, but it at
        // least nicely mirrors our `keyDown = msg.message & 1` logic.
        // FYI: For the key-down/up messages the lowest bit indicates if it's up.
        if ((msg.message & ~1) == WM_KEYDOWN || (msg.message & ~1) == WM_SYSKEYDOWN)
        {
            if (!loggedInteraction)
            {
#if defined(WT_BRANDING_RELEASE)
                constexpr uint8_t branding = 3;
#elif defined(WT_BRANDING_PREVIEW)
                constexpr uint8_t branding = 2;
#elif defined(WT_BRANDING_CANARY)
                constexpr uint8_t branding = 1;
#else
                constexpr uint8_t branding = 0;
#endif
                const uint8_t distribution = IsPackaged()                             ? 2 :
                                             _app.Logic().Settings().IsPortableMode() ? 1 :
                                                                                        0;
                TraceLoggingWrite(
                    g_hWindowsTerminalProvider,
                    "SessionBecameInteractive",
                    TraceLoggingDescription("Event emitted when the session was interacted with"),
                    TraceLoggingValue(branding, "Branding"),
                    TraceLoggingValue(distribution, "Distribution"),
                    TraceLoggingKeyword(MICROSOFT_KEYWORD_MEASURES),
                    TelemetryPrivacyDataTag(PDT_ProductAndServiceUsage));
                loggedInteraction = true;
            }

            const bool keyDown = (msg.message & 1) == 0;
            if (
                // GH#638: The Xaml input stack doesn't allow an application to suppress the "caret browsing"
                // dialog experience triggered when you press F7. Official recommendation from the Xaml
                // team is to catch F7 before we hand it off.
                (msg.wParam == VK_F7 && keyDown) ||
                // GH#6421: System XAML will never send an Alt KeyUp event. Same thing here.
                (msg.wParam == VK_MENU && !keyDown) ||
                // GH#7125: System XAML will show a system dialog on Alt Space.
                // We want to handle it ourselves and there's no way to suppress it.
                // It almost seems like there's a pattern here...
                (msg.wParam == VK_SPACE && msg.message == WM_SYSKEYDOWN))
            {
                _dispatchSpecialKey(msg);
                continue;
            }

            if (msg.message == WM_KEYDOWN)
            {
                const auto vkey = static_cast<WORD>(msg.wParam);

                // Hide the cursor only when the key pressed is an input key (ignore modifier keys).
                if (IsInputKey(vkey))
                {
                    IslandWindow::HideCursor();
                }
            }
        }

        if (IslandWindow::IsCursorHidden())
        {
            IslandWindow::ShowCursorMaybe(msg.message);
        }

        // Agentmaster (UI_THREAD.md §20f): the pointer watches fed by the message loop — every move over a window reaches its
        // AppHost here, before XAML dispatches it (the same message the cursor show above relies on), so no watch of ours
        // needs a XAML PointerMoved handler on the pointer's path. noexcept.
        if (msg.message == WM_POINTERUPDATE)
        {
            _routeLoopPointerMove(msg);
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Agentmaster (Updater.h RunningStampKeeper; UPDATER.md "Quiet after a restart"): the app closes normally — stop the
    // minute heartbeat and mark the stamp closed, so the next launch judges its 20 quiet minutes from THIS moment. First,
    // before the persistence work below, so even a throw there leaves the close recorded. A no-op where no stamp was begun
    // (off Updater::KeepsRunningStamp: a dev or plain unpackaged build) and after WM_ENDSESSION already ended it.
    g_amRunningStamp.EndRun(::Agentmaster::Updater::NowUnixMs());

    _finalizeSessionPersistence();

    if (_notificationIconShown)
    {
        Shell_NotifyIconW(NIM_DELETE, &_notificationIcon);
    }

    // GH#20053: Deferred shortcut stamping. See _setupAumid() for context.
    if (!_pendingAumidLnkPath.empty())
    {
        wil::com_ptr<IShellLinkW> shellLink;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shellLink))))
        {
            if (const auto persistFile = shellLink.try_query<IPersistFile>();
                persistFile && SUCCEEDED(persistFile->Load(_pendingAumidLnkPath.c_str(), STGM_READWRITE)))
            {
                if (const auto propertyStore = shellLink.try_query<IPropertyStore>())
                {
                    wil::unique_prop_variant pv;
                    if (SUCCEEDED(InitPropVariantFromString(_pendingAumid.c_str(), &pv)) &&
                        SUCCEEDED(propertyStore->SetValue(PKEY_AppUserModel_ID, pv)) &&
                        SUCCEEDED(propertyStore->Commit()))
                    {
                        persistFile->Save(_pendingAumidLnkPath.c_str(), TRUE);
                    }
                }
            }
        }
    }

    // There's a mysterious crash in XAML on Windows 10 if you just let _app get destroyed (GH#15410).
    // We also need to ensure that all UI threads exit before WindowEmperor leaves the scope on the main thread (MSFT:46744208).
    // Both problems can be solved and the shutdown accelerated by using TerminateProcess.
    // std::exit(), etc., cannot be used here, because those use ExitProcess for unpackaged applications.
    TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
    __assume(false);
}

void WindowEmperor::_dispatchSpecialKey(const MSG& msg) const
{
    // Each CoreInput window is a child of our IslandWindow.
    // We can figure out the IslandWindow HWND via GetAncestor().
    const auto hwnd = GetAncestor(msg.hwnd, GA_ROOT);
    AppHost* window = nullptr;

    for (const auto& h : _windows)
    {
        const auto w = h->GetWindow();
        if (w && w->GetHandle() == hwnd)
        {
            window = h.get();
            break;
        }
    }

    // Fallback.
    if (!window)
    {
        window = _mostRecentWindow();
        if (!window)
        {
            return;
        }
    }

    const auto vkey = gsl::narrow_cast<uint32_t>(msg.wParam);
    const auto scanCode = gsl::narrow_cast<uint8_t>(msg.lParam >> 16);
    const bool keyDown = (msg.message & 1) == 0;
    window->OnDirectKeyEvent(vkey, scanCode, keyDown);
}

// Agentmaster (UI_THREAD.md §20f): see WindowEmperor.h. _dispatchSpecialKey's mapping (each CoreInput window is a child of
// its IslandWindow), without its fallback: a key must reach SOME window, a move over a window that is not ours (a windowed
// popup is a top-level window of its own) is watched by nobody, as XAML's own handlers never heard it either.
void WindowEmperor::_routeLoopPointerMove(const MSG& msg) const noexcept
{
    const auto root = GetAncestor(msg.hwnd, GA_ROOT);
    if (!root)
    {
        return;
    }
    for (const auto& h : _windows)
    {
        if (!h)
        {
            continue;
        }
        const auto w = h->GetWindow();
        if (w && w->GetHandle() == root)
        {
            h->OnLoopPointerMove(msg); // noexcept; it neither creates nor closes a window, so _windows stays as it is
            return;
        }
    }
}

void WindowEmperor::_dispatchCommandline(winrt::TerminalApp::CommandlineArgs args, std::wstring_view handoffReply)
{
    _assertIsMainThread();

    const auto exitCode = args.ExitCode();

    if (const auto msg = args.ExitMessage(); !msg.empty())
    {
        // Agentmaster (CallerSink.h HandoffReply; doc/agentmaster/CLI.md §2b): a line handed over by another process
        // (`agentmaster --version` while the app runs) opens this box HERE, out of reach of that process's console.
        // Write it into the sender's reply section now, before the WM_COPYDATA handler returns: the sender, still
        // waiting in SendMessageTimeoutW, echoes it to its caller. (The box itself is echoed only by a process that
        // has a caller sink: _showMessageBox.)
        if (!handoffReply.empty())
        {
            const auto title = GetStringResource(exitCode != 0 ? IDS_ERROR_DIALOG_TITLE : IDS_HELP_DIALOG_TITLE);
            ::Agentmaster::HandoffReply::Write(handoffReply, { std::wstring{ title }, std::wstring{ msg }, GetCurrentProcessId() });
        }
        _showMessageBox(msg, exitCode != 0);
        return;
    }

    if (exitCode != 0)
    {
        return;
    }

    const auto parsedTarget = args.TargetWindow();
    WindowingMode windowingBehavior = WindowingMode::UseNew;
    uint64_t windowId = 0;
    winrt::hstring windowName;

    // Figure out the windowing behavior the caller wants
    // and get the sanitized window ID (if any) and window name (if any).
    if (parsedTarget.empty())
    {
        windowingBehavior = _app.Logic().Settings().GlobalSettings().WindowingBehavior();
    }
    else if (const auto opt = til::parse_signed<int64_t>(parsedTarget, 10))
    {
        // Negative window IDs map to WindowingMode::UseNew.
        if (*opt > 0)
        {
            windowId = gsl::narrow_cast<uint64_t>(*opt);
        }
        else if (*opt == 0)
        {
            windowingBehavior = WindowingMode::UseExisting;
        }
    }
    else if (parsedTarget == L"last")
    {
        windowingBehavior = WindowingMode::UseExisting;
    }
    // A window name of "new" maps to WindowingMode::UseNew.
    else if (parsedTarget != L"new")
    {
        windowName = parsedTarget;
    }

    AppHost* window = nullptr;

    // Map from the windowing behavior, ID, and name to a window.
    if (windowId)
    {
        window = GetWindowById(windowId);
    }
    else if (!windowName.empty())
    {
        window = GetWindowByName(windowName);
    }
    else
    {
        switch (windowingBehavior)
        {
        case WindowingMode::UseAnyExisting:
            window = _mostRecentWindow();
            break;
        case WindowingMode::UseExisting:
            _dispatchCommandlineCurrentDesktop(std::move(args));
            return;
        default:
            break;
        }
    }

    if (window)
    {
        window->DispatchCommandline(std::move(args));
    }
    else
    {
        winrt::TerminalApp::WindowRequestedArgs request{ windowId, std::move(args) };
        request.WindowName(std::move(windowName));
        CreateNewWindow(std::move(request));
    }
}

void WindowEmperor::_dispatchCommandlineCommon(winrt::array_view<const winrt::hstring> args, wil::zwstring_view currentDirectory, wil::zwstring_view envString, uint32_t showWindowCommand, std::wstring_view handoffReply)
{
    // Agentmaster (the Debug Mode escape hatch; ProfileBootstrap.h IsDebugPackage): `--debug`
    // (or `-debug`) turns on Debug Mode, the gate for debug-only features, in any build. It is NOT a
    // Windows Terminal commandline option, so strip it here — the ONE choke every dispatch path funnels
    // through (fresh launch, the reopen loop, AND the single-instance WM_COPYDATA handoff) — before the
    // args reach the WT parser, which would otherwise reject the unknown option. The enablement itself
    // reads GetCommandLineW()/AGENTMASTER_DEBUG directly (this filter does not touch either), so the
    // token still registers; the strip only keeps it from breaking window creation.
    std::vector<winrt::hstring> filtered;
    filtered.reserve(args.size());
    for (const auto& a : args)
    {
        if (til::equals_insensitive_ascii(std::wstring_view{ a }, L"--debug") ||
            til::equals_insensitive_ascii(std::wstring_view{ a }, L"-debug"))
        {
            continue;
        }
        filtered.push_back(a);
    }

    winrt::TerminalApp::CommandlineArgs c;
    c.Commandline(filtered);
    c.CurrentDirectory(currentDirectory);
    c.CurrentEnvironment(envString);
    c.ShowWindowCommand(showWindowCommand);
    _dispatchCommandline(std::move(c), handoffReply);
}

// This is an implementation-detail of _dispatchCommandline().
safe_void_coroutine WindowEmperor::_dispatchCommandlineCurrentDesktop(winrt::TerminalApp::CommandlineArgs args)
{
    std::shared_ptr<AppHost> mostRecent;
    AppHost* window = nullptr;

    if (winrt::guid currentDesktop; VirtualDesktopUtils::GetCurrentVirtualDesktopId(reinterpret_cast<GUID*>(&currentDesktop)))
    {
        int64_t max = INT64_MIN;
        for (const auto& w : _windows)
        {
            const auto lastActivatedTime = w->GetLastActivatedTime();
            const auto desktopId = co_await w->GetVirtualDesktopId();
            if (desktopId == currentDesktop && lastActivatedTime > max)
            {
                max = lastActivatedTime;
                mostRecent = w;
            }
        }

        // GetVirtualDesktopId(), as current implemented, should always return on the main thread.
        _assertIsMainThread();
        window = mostRecent.get();
    }
    else
    {
        // If virtual desktops have never been used, and in turn Explorer never set them up,
        // GetCurrentVirtualDesktopId will return false. In this case just use the current (only) desktop.
        window = _mostRecentWindow();
    }

    if (window)
    {
        window->DispatchCommandline(std::move(args));
    }
    else
    {
        CreateNewWindow(winrt::TerminalApp::WindowRequestedArgs{ 0, std::move(args) });
    }
}

bool WindowEmperor::_summonWindow(const SummonWindowSelectionArgs& args) const
{
    _assertIsMainThread();

    AppHost* window = nullptr;

    if (args.WindowID)
    {
        for (const auto& w : _windows)
        {
            if (w->Logic().WindowProperties().WindowId() == args.WindowID)
            {
                window = w.get();
                break;
            }
        }
    }
    else if (!args.WindowName.empty())
    {
        for (const auto& w : _windows)
        {
            if (w->Logic().WindowProperties().WindowName() == args.WindowName)
            {
                window = w.get();
                break;
            }
        }
    }
    else
    {
        window = _mostRecentWindow();
    }

    if (!window)
    {
        return false;
    }

    window->HandleSummon(args.SummonBehavior);
    return true;
}

void WindowEmperor::FocusTabInAnyWindow(const winrt::TerminalApp::Tab& tab) const
{
    _assertIsMainThread();

    for (const auto& w : _windows)
    {
        if (w->Logic().FocusTab(tab))
        {
            winrt::TerminalApp::SummonWindowBehavior summonArgs;
            summonArgs.MoveToCurrentDesktop(false);
            summonArgs.DropdownDuration(0);
            summonArgs.ToMonitor(winrt::TerminalApp::MonitorBehavior::InPlace);
            summonArgs.ToggleVisibility(false);
            w->HandleSummon(std::move(summonArgs));
            return;
        }
    }
}

void WindowEmperor::_summonAllWindows() const
{
    _assertIsMainThread();

    TerminalApp::SummonWindowBehavior args;
    args.ToggleVisibility(false);

    for (const auto& window : _windows)
    {
        window->HandleSummon(args);
    }
}

#pragma region WindowProc

static WindowEmperor* GetThisFromHandle(HWND const window) noexcept
{
    const auto data = GetWindowLongPtrW(window, GWLP_USERDATA);
    return reinterpret_cast<WindowEmperor*>(data);
}

[[nodiscard]] LRESULT __stdcall WindowEmperor::_wndProc(HWND const window, UINT const message, WPARAM const wparam, LPARAM const lparam) noexcept
{
    if (const auto that = GetThisFromHandle(window))
    {
        return that->_messageHandler(window, message, wparam, lparam);
    }

    if (WM_NCCREATE == message)
    {
        const auto cs = reinterpret_cast<CREATESTRUCT*>(lparam);
        const auto that = static_cast<WindowEmperor*>(cs->lpCreateParams);
        that->_window.reset(window);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(that));
    }

    return DefWindowProcW(window, message, wparam, lparam);
}

void WindowEmperor::_createMessageWindow(const wchar_t* className)
{
    const auto instance = reinterpret_cast<HINSTANCE>(&__ImageBase);
    const auto icon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APPICON));

    const WNDCLASS wc{
        .lpfnWndProc = &_wndProc,
        .hInstance = instance,
        .hIcon = icon,
        .lpszClassName = className,
    };
    RegisterClassW(&wc);

    WM_TASKBARCREATED = RegisterWindowMessageW(L"TaskbarCreated");

    // NOTE: This cannot be a HWND_MESSAGE window as otherwise we don't
    // receive any HWND_BROADCAST messages, like WM_QUERYENDSESSION.
    // NOTE: Before CreateWindowExW() returns it invokes our WM_NCCREATE
    // message handler, which then stores the HWND in this->_window.
    WINRT_VERIFY(CreateWindowExW(
        /* dwExStyle    */ 0,
        /* lpClassName  */ className,
        /* lpWindowName */ L"Windows Terminal",
        /* dwStyle      */ 0,
        /* X            */ 0,
        /* Y            */ 0,
        /* nWidth       */ 0,
        /* nHeight      */ 0,
        /* hWndParent   */ nullptr,
        /* hMenu        */ nullptr,
        /* hInstance    */ instance,
        /* lpParam      */ this));

    _notificationIcon.cbSize = sizeof(NOTIFYICONDATA);
    _notificationIcon.hWnd = _window.get();
    _notificationIcon.uID = 1;
    _notificationIcon.uFlags = NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP | NIF_ICON;
    _notificationIcon.uCallbackMessage = WM_NOTIFY_FROM_NOTIFICATION_AREA;
    _notificationIcon.hIcon = icon;
    _notificationIcon.uVersion = NOTIFYICON_VERSION_4;

    // AppName happens to be in the ContextMenu's Resources, see GH#12264
    const ScopedResourceLoader loader{ L"TerminalApp/ContextMenu" };
    const auto appNameLoc = loader.GetLocalizedString(L"AppName");
    StringCchCopy(_notificationIcon.szTip, ARRAYSIZE(_notificationIcon.szTip), appNameLoc.c_str());
}

// Posts a WM_QUIT as soon as we have no reason to exist anymore.
// That basically means no windows and no message boxes.
void WindowEmperor::_postQuitMessageIfNeeded() const
{
    if (
        _messageBoxCount <= 0 &&
        _windowCount <= 0 &&
        !_app.Logic().Settings().GlobalSettings().AllowHeadless())
    {
        PostQuitMessage(0);
    }
}

safe_void_coroutine WindowEmperor::_showMessageBox(winrt::hstring message, bool error)
{
    // Prevent the main loop from exiting until the message box is closed.
    // Once the loop exits, the app exits, and the message box will be closed.
    _messageBoxCount += 1;
    const auto decrement = wil::scope_exit([hwnd = _window.get()]() noexcept {
        PostMessageW(hwnd, WM_MESSAGE_BOX_CLOSED, 0, 0);
    });

    // Agentmaster (CallerSink.h; doc/agentmaster/CLI.md §2b): taken HERE, on the main thread, before the hop below. The
    // main thread goes on into the message loop, where the startup releases the caller's console; this Hold keeps it
    // until the box below was echoed and answered (`agentmaster --help` with no app running reaches this).
    ::Agentmaster::CallerSink::Hold echoHold;

    // We must yield to a background thread, because MessageBoxW() is a blocking call, and we can't
    // block the main thread. That would prevent us from servicing WM_COPYDATA messages and similar.
    //
    // NOTE: All remaining code of this function doesn't touch `this`, so we don't need weak/strong_ref.
    // NOTE NOTE: Don't touch `this` when you make changes here.
    co_await winrt::resume_background();

    const auto messageTitle = error ? IDS_ERROR_DIALOG_TITLE : IDS_HELP_DIALOG_TITLE;
    const auto messageIcon = error ? MB_ICONERROR : MB_ICONWARNING;
    // The dialog cannot have our _window as the parent, because that one is always hidden/invisible.
    // TODO:GH#4134: polish this dialog more, to make the text more like msiexec /?
    // Agentmaster (DialogEcho.h): echoed to the command's console with its answer, like every dialog of this exe.
    ::Agentmaster::DialogEcho::ShowMessageBox(nullptr, message.c_str(), GetStringResource(messageTitle).c_str(), MB_OK | messageIcon);
}

LRESULT WindowEmperor::_messageHandler(HWND window, UINT const message, WPARAM const wParam, LPARAM const lParam) noexcept
{
    try
    {
        switch (message)
        {
        case WM_CLOSE_TERMINAL_WINDOW:
        {
            const auto globalSettings = _app.Logic().Settings().GlobalSettings();
            // Keep the last window in the array so that we can persist it on exit.
            // We check for AllowHeadless(), as that being true prevents us from ever quitting in the first place.
            // (= If we avoided closing the last window you wouldn't be able to reach a headless state.)
            const auto shouldKeepWindow =
                _windows.size() == 1 &&
                globalSettings.ShouldUsePersistedLayout() &&
                !globalSettings.AllowHeadless();

            if (!shouldKeepWindow)
            {
                // Did the window counter get out of sync? It shouldn't.
                assert(_windowCount == gsl::narrow_cast<int32_t>(_windows.size()));

                // !!! NOTE !!!
                // At least theoretically the lParam pointer may be invalid.
                // We should only access it if we find it in our _windows array.
                const auto host = reinterpret_cast<AppHost*>(lParam);
                auto it = _windows.begin();
                const auto end = _windows.end();

                for (; it != end; ++it)
                {
                    if (host == it->get())
                    {
                        // NOTE: AppHost::Close is highly non-trivial.
                        //
                        // It _may_ call into XAML, which _may_ pump the message loop, which would then recursively
                        // re-enter this function, which _may_ then handle another WM_CLOSE_TERMINAL_WINDOW,
                        // which would change the _windows array, and invalidate our iterator and crash.
                        //
                        // We can prevent this by deferring Close() until after the erase() call.
                        //
                        // Wrapping it in an exception handler will prevent us from losing track of the window count, at
                        // the perceived cost of leaking all the resources. However, the resources were being leaked
                        // anyway (since we threw and exited this message handler) so this at least gives back our
                        // deterministic window count management.
                        const auto strong = *it;
                        _windows.erase(it);
                        try
                        {
                            strong->Close();
                        }
                        CATCH_LOG();
                        break;
                    }
                }
            }

            // Counterpart specific to CreateNewWindow().
            _windowCount -= 1;
            _postQuitMessageIfNeeded();
            return 0;
        }
        case WM_MESSAGE_BOX_CLOSED:
            // Counterpart specific to _showMessageBox().
            _messageBoxCount -= 1;
            _postQuitMessageIfNeeded();
            return 0;
        case WM_IDENTIFY_ALL_WINDOWS:
            for (const auto& host : _windows)
            {
                host->Logic().IdentifyWindow();
            }
            return 0;
        case WM_NOTIFY_FROM_NOTIFICATION_AREA:
            switch (LOWORD(lParam))
            {
            case NIN_SELECT:
            case NIN_KEYSELECT:
            {
                SummonWindowSelectionArgs args;
                args.SummonBehavior.MoveToCurrentDesktop(false);
                args.SummonBehavior.ToMonitor(winrt::TerminalApp::MonitorBehavior::InPlace);
                args.SummonBehavior.ToggleVisibility(false);
                std::ignore = _summonWindow(std::move(args));
                break;
            }
            case WM_CONTEXTMENU:
                _notificationAreaMenuRequested(wParam);
                break;
            default:
                break;
            }
            return 0;
        case WM_WINDOWPOSCHANGING:
        {
            // No, we really don't want this window to be visible. It hides the buggy CoreWindow that XAML creates.
            // We can't make it a HWND_MESSAGE window, because then we don't get WM_QUERYENDSESSION messages.
            const auto wp = reinterpret_cast<WINDOWPOS*>(lParam);
            wp->flags &= ~SWP_SHOWWINDOW;
            return 0;
        }
        case WM_MENUCOMMAND:
            _notificationAreaMenuClicked(wParam, lParam);
            return 0;
        case WM_SETTINGCHANGE:
            // Currently, we only support checking when the OS theme changes. In that case, wParam is 0.
            // GH#15102: Re-evaluate when we decide to reload env vars.
            //
            // ImmersiveColorSet seems to be the notification that the OS theme
            // changed. If that happens, let the app know, so it can hot-reload
            // themes, color schemes that might depend on the OS theme
            if (wParam == 0 && lParam != 0 && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0)
            {
                // GH#15732: Don't update the settings, unless the theme
                // _actually_ changed. ImmersiveColorSet gets sent more often
                // than just on a theme change. It notably gets sent when the PC
                // is locked, or the UAC prompt opens.
                const auto isCurrentlyDark = Theme::IsSystemInDarkTheme();
                if (isCurrentlyDark != _currentSystemThemeIsDark)
                {
                    _currentSystemThemeIsDark = isCurrentlyDark;

                    // GH#19505: WM_SETTINGCHANGE gets sent out with a SendMessage() call, which means
                    // that COM methods marked as [input_sync] cannot be called. Well, our CascadiaSettings
                    // loader does call such methods. This results in RPC_E_CANTCALLOUT_ININPUTSYNCCALL, aka:
                    // "An outgoing call cannot be made since the application is dispatching an input-synchronous call."
                    // The solution is to simply do it in another tick.
                    _app.Logic().ReloadSettingsThrottled();
                }
            }
            return 0;
        case WM_COPYDATA:
            if (const auto cds = reinterpret_cast<COPYDATASTRUCT*>(lParam); cds->dwData == TERMINAL_HANDOFF_MAGIC)
            {
                const auto handoff = deserializeHandoffPayload(static_cast<const uint8_t*>(cds->lpData), static_cast<const uint8_t*>(cds->lpData) + cds->cbData);
                const auto argv = commandlineToArgArray(handoff.args.c_str());
                // When a toast notification is clicked, Windows launches a new
                // wt.exe with "--from-toast". That instance hands off here via
                // WM_COPYDATA. We already handle activation in-process via the
                // toast's Activated event, so just ignore this handoff.
                if (argv.size() != 2 || argv[1] != L"--from-toast")
                {
                    // Agentmaster: the sender's reply section (CallerSink.h HandoffReply), for a dialog this line opens.
                    _dispatchCommandlineCommon(argv, handoff.cwd, handoff.env, handoff.show, handoff.reply);
                }
            }
            return 0;
        case WM_HOTKEY:
            _hotkeyPressed(static_cast<long>(wParam));
            return 0;
        case WM_TIMER:
            // Agentmaster: the hourly update autocheck (armed by _setupUpdateAutocheck). Run the
            // bounded network round-trip + the modal prompt on a DETACHED background thread so the UI
            // never blocks (the prompt is pure Win32, pumping its own nested loop, so it's safe off the
            // UI thread; startup uses the same nullptr-owner prompt). The in-flight flag prevents
            // stacking a second check/prompt while one is still showing (e.g. the user leaves the dialog
            // open past the next tick); it lives in a shared_ptr and the worker captures ONLY that (never
            // `this`), so a late finish after teardown can't dangle.
            if (wParam == AM_UPDATE_CHECK_TIMER_ID)
            {
                auto expected = false;
                if (_updateCheckInFlight->compare_exchange_strong(expected, true))
                {
                    try
                    {
                        std::thread([flag = _updateCheckInFlight]() {
                            // RunPeriodicUpdateCheck is contractually no-throw (its whole body is
                            // try/caught); store + TerminateProcess are noexcept — so this detached
                            // worker never lets an exception escape (no std::terminate), and the flag
                            // is always cleared before we might exit.
                            const auto launched = ::Agentmaster::Updater::RunPeriodicUpdateCheck(nullptr);
                            flag->store(false, std::memory_order_release);
                            if (launched)
                            {
                                // The installer is running and waiting on our PID; exit so the package
                                // isn't in use (like the startup update path + the single-instance handoff).
                                TerminateProcess(GetCurrentProcess(), gsl::narrow_cast<UINT>(0));
                            }
                        }).detach();
                    }
                    catch (...)
                    {
                        // std::thread construction can throw (resource limits). Clear the guard we just
                        // set so the NEXT tick can retry — otherwise a single failed spawn would wedge
                        // the hourly check for the rest of the process lifetime.
                        _updateCheckInFlight->store(false, std::memory_order_release);
                        LOG_CAUGHT_EXCEPTION();
                    }
                }
                return 0;
            }
            break;
        case WM_QUERYENDSESSION:
            // For WM_QUERYENDSESSION and WM_ENDSESSION, refer to:
            // https://docs.microsoft.com/en-us/windows/win32/rstmgr/guidelines-for-applications
            // ENDSESSION_CLOSEAPP: The application is using a file that must be replaced,
            // the system is being serviced, or system resources are exhausted.
            RegisterApplicationRestart(nullptr, RESTART_NO_CRASH | RESTART_NO_HANG);
            return TRUE;
        case WM_ENDSESSION:
            // Agentmaster (Updater.h RunningStampKeeper): Windows may end the process any time after this message returns,
            // before the message loop below gets to its own EndRun — so the close is recorded here, first. Idempotent.
            g_amRunningStamp.EndRun(::Agentmaster::Updater::NowUnixMs());
            _finalizeSessionPersistence();
            _skipPersistence = true;
            PostQuitMessage(0);
            return 0;
        default:
            // We'll want to receive this message when explorer.exe restarts
            // so that we can re-add our icon to the notification area.
            // This unfortunately isn't a switch case because we register the
            // message at runtime.
            if (message == WM_TASKBARCREATED)
            {
                _notificationIconShown = false;
                _checkWindowsForNotificationIcon();
                return 0;
            }
        }
    }
    catch (...)
    {
        LOG_CAUGHT_EXCEPTION();
    }

    return DefWindowProcW(window, message, wParam, lParam);
}

void WindowEmperor::_setupSessionPersistence(bool enabled)
{
    if (!enabled)
    {
        _persistStateTimer.Stop();
        return;
    }
    _persistStateTimer.Interval(std::chrono::minutes(5));
    _persistStateTimer.Tick([&](auto&&, auto&&) {
        _persistState(ApplicationState::SharedInstance());
    });
    _persistStateTimer.Start();
}

// Agentmaster (Updater.h): the hourly in-app update autocheck — the running-app twin of the startup
// check (which already ran once, before the window-restoration prompt). Every hour we re-ask GitHub
// for a newer release and, if one exists (and the user hasn't postponed/skipped it), show the SAME
// Update-now / Postpone / Not-now prompt. On "Update now" the embedded installer launches and we exit
// so the package isn't in use while it upgrades + relaunches (durability rules make the workspace
// reopen on the updated relaunch — PERSISTENCE.md §13.5 / Rule #16).
//
// The tick is a plain Win32 WM_TIMER on the message window (_window) — the emperor thread's message
// loop always pumps it, so it doesn't depend on the XAML DispatcherTimer (which our DefaultProfile
// mode never starts). The check itself — the bounded network round-trip AND the modal TaskDialog —
// runs on a DETACHED background thread (see the WM_TIMER handler) so the UI never blocks.
//
// It also starts the running stamp's minute heartbeat (Updater.h RunningStampKeeper), which tells the
// NEXT launch when this run was last alive: a launch within 20 minutes of it offers no update.
void WindowEmperor::_setupUpdateAutocheck()
{
    // Agentmaster (Updater.h RunningStampKeeper; UPDATER.md "Quiet after a restart"): keep this run's stamp fresh every
    // minute — on a thread-pool timer, NOT another WM_TIMER here: this is the one UI thread of every window, and a file
    // write on a slow or scanned disk would stall all of them. Its point is the run that never closes (a crash, a kill, a
    // swap's stop): the next launch still finds a "last seen running" at most a minute old. Kept wherever the launch began
    // the stamp (Updater::KeepsRunningStamp: the updater's channel, and a release package in a layout folder, which is off
    // the channel below); StartHeartbeat does nothing when no stamp was begun, and logs its own failure to start.
    if (::Agentmaster::Updater::KeepsRunningStamp())
    {
        g_amRunningStamp.StartHeartbeat();
    }
    // Gated to the published RELEASE install (or forced via AGENTMASTER_UPDATE_STARTUP) exactly like
    // the startup check — a dev/unpackaged build, and a release package registered from a layout folder
    // (a layout swap updates it), never start the timer at all.
    if (!::Agentmaster::Updater::IsUpdaterChannel())
    {
        return;
    }
    // WM_TIMER is low priority (delivered only when the queue is otherwise idle), which is exactly
    // right for an hourly, non-urgent check. _window exists by now (_createMessageWindow ran above).
    SetTimer(_window.get(), AM_UPDATE_CHECK_TIMER_ID, AM_UPDATE_CHECK_INTERVAL_MS, nullptr);
    // Anchor the [update] trail: every later "check (periodic) …" line pairs against this arm, so a
    // missing hourly line is diagnosable (timer never armed vs a tick that didn't run). Guarded —
    // the timer is ALREADY armed above; a logging hiccup (profile resolve / alloc) must not take
    // down window-setup on the launch path.
    try
    {
        ::Agentmaster::Updater::LogUpdate(::Agentmaster::Profiles::ResolveProfileDir(), L"hourly autocheck armed (every 60m; first tick in 60m)");
    }
    catch (...)
    {
        LOG_CAUGHT_EXCEPTION();
    }
}

void WindowEmperor::_persistState(const ApplicationState& state) const
{
    // Calling an `ApplicationState` setter triggers a write to state.json.
    // With this if condition we avoid an unnecessary write when persistence is disabled.
    if (state.PersistedWindowLayouts())
    {
        state.PersistedWindowLayouts(nullptr);
    }

    if (_app.Logic().Settings().GlobalSettings().FirstWindowPreference() != FirstWindowPreference::DefaultProfile)
    {
        for (const auto& w : _windows)
        {
            w->Logic().PersistState();
        }
    }

    // Ensure to write the state.json
    state.Flush();
}

void WindowEmperor::_finalizeSessionPersistence() const
{
    using namespace std::string_view_literals;

    if (_skipPersistence)
    {
        // We received WM_ENDSESSION and persisted the state.
        // We don't need to persist it again.
        return;
    }

    const auto state = ApplicationState::SharedInstance();

    _persistState(state);

    const auto firstWindowPreference = _app.Logic().Settings().GlobalSettings().FirstWindowPreference();
    const auto wantsPersistence = firstWindowPreference != FirstWindowPreference::DefaultProfile;

    // If we neither need a cleanup nor want to persist, we can exit early.
    if (!_needsPersistenceCleanup && !wantsPersistence)
    {
        return;
    }

    const std::filesystem::path settingsDirectory{ std::wstring_view{ CascadiaSettings::SettingsDirectory() } };
    const auto admin = _app.Logic().IsRunningElevated();
    const auto filenamePrefix = admin ? L"elevated_"sv : L"buffer_"sv;
    const auto persistBuffers = firstWindowPreference == FirstWindowPreference::PersistedLayoutAndContent;
    std::unordered_set<std::wstring, til::transparent_hstring_hash, til::transparent_hstring_equal_to> bufferFilenames;

    if (persistBuffers)
    {
        // If the app is running elevated, we create files with a mandatory
        // integrity label (ML) of "High" (HI) for reading and writing (NR, NW).
        wil::unique_hlocal_security_descriptor sd;
        SECURITY_ATTRIBUTES sa{};
        if (admin)
        {
            unsigned long cb;
            THROW_IF_WIN32_BOOL_FALSE(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"S:(ML;;NRNW;;;HI)", SDDL_REVISION_1, wil::out_param_ptr<PSECURITY_DESCRIPTOR*>(sd), &cb));
            sa.nLength = sizeof(SECURITY_ATTRIBUTES);
            sa.lpSecurityDescriptor = sd.get();
        }

        // Persist all terminal buffers to "buffer_{guid}.txt" files.
        // We remember the filenames so that we can clean up old ones later.
        for (const auto& w : _windows)
        {
            const auto panes = w->Logic().Panes();
            for (const auto pane : panes)
            {
                try
                {
                    const auto term = pane.try_as<winrt::TerminalApp::ITerminalPaneContent>();
                    if (!term)
                    {
                        continue;
                    }
                    const auto control = term.GetTermControl();
                    if (!control)
                    {
                        continue;
                    }
                    const auto connection = control.Connection();
                    if (!connection)
                    {
                        continue;
                    }
                    const auto sessionId = connection.SessionId();
                    if (sessionId == winrt::guid{})
                    {
                        continue;
                    }

                    auto filename = fmt::format(FMT_COMPILE(L"{}{}.txt"), filenamePrefix, sessionId);
                    const auto path = settingsDirectory / filename;

                    if (wil::unique_hfile file{ CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) })
                    {
                        control.PersistTo(reinterpret_cast<int64_t>(file.get()));
                        bufferFilenames.emplace(std::move(filename));
                    }
                }
                CATCH_LOG();
            }
        }
    }

    // Now remove the "buffer_{guid}.txt" files that shouldn't be there.
    if (_needsPersistenceCleanup)
    {
        const auto filter = fmt::format(FMT_COMPILE(L"{}\\{}*"), settingsDirectory.native(), filenamePrefix);

        // This could also use std::filesystem::directory_iterator.
        // I was just slightly bothered by how it doesn't have a O(1) .filename()
        // function, even though the underlying Win32 APIs provide it for free.
        // Both work fine.
        WIN32_FIND_DATAW ffd;
        const wil::unique_hfind handle{ FindFirstFileExW(filter.c_str(), FindExInfoBasic, &ffd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH) };
        if (!handle)
        {
            return;
        }

        do
        {
            const auto nameLen = wcsnlen_s(&ffd.cFileName[0], ARRAYSIZE(ffd.cFileName));
            const std::wstring_view filename{ &ffd.cFileName[0], nameLen };
            if (!bufferFilenames.contains(filename))
            {
                std::filesystem::remove(settingsDirectory / filename);
            }
        } while (FindNextFileW(handle.get(), &ffd));
    }
}

void WindowEmperor::_notificationAreaMenuRequested(const WPARAM wParam)
{
    const auto menu = CreatePopupMenu();
    if (!menu)
    {
        assert(false);
        return;
    }

    static constexpr MENUINFO mi{
        .cbSize = sizeof(MENUINFO),
        .fMask = MIM_STYLE | MIM_APPLYTOSUBMENUS | MIM_MENUDATA,
        .dwStyle = MNS_NOTIFYBYPOS,
    };
    SetMenuInfo(menu, &mi);

    // The "Focus Terminal" menu item.
    AppendMenuW(menu, MF_STRING, 0, RS_(L"NotificationIconFocusTerminal").c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, L"");

    // A submenu to focus a specific window. Lists all windows that we manage.
    if (const auto submenu = CreatePopupMenu())
    {
        static constexpr MENUINFO submenuInfo{
            .cbSize = sizeof(MENUINFO),
            .fMask = MIM_MENUDATA,
            .dwStyle = MNS_NOTIFYBYPOS,
        };
        SetMenuInfo(submenu, &submenuInfo);

        std::wstring displayText;
        displayText.reserve(64);

        for (const auto& host : _windows)
        {
            const auto logic = host->Logic();
            const auto props = logic.WindowProperties();
            const auto id = props.WindowId();

            displayText.clear();
            fmt::format_to(std::back_inserter(displayText), L"#{}", id);
            if (const auto title = logic.Title(); !title.empty())
            {
                fmt::format_to(std::back_inserter(displayText), L": {}", title);
            }
            if (const auto name = props.WindowName(); !name.empty())
            {
                fmt::format_to(std::back_inserter(displayText), L" [{}]", name);
            }

            AppendMenuW(submenu, MF_STRING, gsl::narrow_cast<UINT_PTR>(id), displayText.c_str());
        }

        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), RS_(L"NotificationIconWindowSubmenu").c_str());
    }

    // We'll need to set our window to the foreground before calling
    // TrackPopupMenuEx or else the menu won't dismiss when clicking away.
    SetForegroundWindow(_window.get());

    // User can select menu items with the left and right buttons.
    const auto rightAlign = GetSystemMetrics(SM_MENUDROPALIGNMENT) != 0;
    const UINT uFlags = TPM_RIGHTBUTTON | (rightAlign ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    TrackPopupMenuEx(menu, uFlags, GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam), _window.get(), nullptr);

    if (_currentWindowMenu)
    {
        // This will recursively destroy the submenu(s) as well.
        DestroyMenu(_currentWindowMenu);
    }
    _currentWindowMenu = menu;
}

void WindowEmperor::_notificationAreaMenuClicked(const WPARAM wParam, const LPARAM lParam) const
{
    const auto menu = reinterpret_cast<HMENU>(lParam);
    const auto menuItemIndex = LOWORD(wParam);
    const auto windowId = GetMenuItemID(menu, menuItemIndex);

    // _notificationAreaMenuRequested constructs each menu item with an ID
    // that is either 0 for "Focus Terminal" or >0 for a specific window ID.
    // This works well for us because valid window IDs are always >0.
    SummonWindowSelectionArgs args;
    args.WindowID = windowId;
    args.SummonBehavior.ToggleVisibility(false);
    args.SummonBehavior.MoveToCurrentDesktop(false);
    args.SummonBehavior.ToMonitor(winrt::TerminalApp::MonitorBehavior::InPlace);
    std::ignore = _summonWindow(std::move(args));
}

#pragma endregion
#pragma region GlobalHotkeys

void WindowEmperor::_hotkeyPressed(const long hotkeyIndex)
{
    if (hotkeyIndex < 0 || static_cast<size_t>(hotkeyIndex) > _hotkeys.size())
    {
        return;
    }

    const auto& summonArgs = til::at(_hotkeys, hotkeyIndex);

    // desktop:any - MoveToCurrentDesktop=false, OnCurrentDesktop=false
    // desktop:toCurrent - MoveToCurrentDesktop=true, OnCurrentDesktop=false
    // desktop:onCurrent - MoveToCurrentDesktop=false, OnCurrentDesktop=true
    SummonWindowSelectionArgs args;
    args.WindowName = summonArgs.Name();
    args.OnCurrentDesktop = summonArgs.Desktop() == DesktopBehavior::OnCurrent;
    args.SummonBehavior.MoveToCurrentDesktop(summonArgs.Desktop() == DesktopBehavior::ToCurrent);
    args.SummonBehavior.ToggleVisibility(summonArgs.ToggleVisibility());
    args.SummonBehavior.DropdownDuration(summonArgs.DropdownDuration());

    switch (summonArgs.Monitor())
    {
    case MonitorBehavior::Any:
        args.SummonBehavior.ToMonitor(TerminalApp::MonitorBehavior::InPlace);
        break;
    case MonitorBehavior::ToCurrent:
        args.SummonBehavior.ToMonitor(TerminalApp::MonitorBehavior::ToCurrent);
        break;
    case MonitorBehavior::ToMouse:
        args.SummonBehavior.ToMonitor(TerminalApp::MonitorBehavior::ToMouse);
        break;
    }

    if (_summonWindow(args))
    {
        return;
    }

    hstring argv[] = { L"wt", L"-w", summonArgs.Name() };
    if (argv[2].empty())
    {
        argv[2] = L"new";
    }

    const wil::unique_environstrings_ptr envMem{ GetEnvironmentStringsW() };
    const auto env = stringFromDoubleNullTerminated(envMem.get());
    const auto cwd = wil::GetCurrentDirectoryW<std::wstring>();
    _dispatchCommandlineCommon(argv, cwd, env, SW_SHOWDEFAULT);
}

void WindowEmperor::_registerHotKey(const int index, const winrt::Microsoft::Terminal::Control::KeyChord& hotkey) noexcept
{
    const auto vkey = hotkey.Vkey();
    auto hotkeyFlags = MOD_NOREPEAT;
    {
        const auto modifiers = hotkey.Modifiers();
        WI_SetFlagIf(hotkeyFlags, MOD_WIN, WI_IsFlagSet(modifiers, VirtualKeyModifiers::Windows));
        WI_SetFlagIf(hotkeyFlags, MOD_ALT, WI_IsFlagSet(modifiers, VirtualKeyModifiers::Menu));
        WI_SetFlagIf(hotkeyFlags, MOD_CONTROL, WI_IsFlagSet(modifiers, VirtualKeyModifiers::Control));
        WI_SetFlagIf(hotkeyFlags, MOD_SHIFT, WI_IsFlagSet(modifiers, VirtualKeyModifiers::Shift));
    }

    // TODO GH#8888: We should display a warning of some kind if this fails.
    // This can fail if something else already bound this hotkey.
    LOG_IF_WIN32_BOOL_FALSE(::RegisterHotKey(_window.get(), index, hotkeyFlags, vkey));
}

// Method Description:
// - Call UnregisterHotKey once for each previously registered hotkey.
// Return Value:
// - <none>
void WindowEmperor::_unregisterHotKey(const int index) noexcept
{
    LOG_IF_WIN32_BOOL_FALSE(::UnregisterHotKey(_window.get(), index));
}

void WindowEmperor::_setupGlobalHotkeys()
{
    // Unregister all previously registered hotkeys.
    //
    // RegisterHotKey(), will not unregister hotkeys automatically.
    // If a hotkey with a given HWND and ID combination already exists
    // then a duplicate one will be added, which we don't want.
    // (Additionally we want to remove hotkeys that were removed from the settings.)
    for (auto i = 0, count = gsl::narrow_cast<int>(_hotkeys.size()); i < count; ++i)
    {
        _unregisterHotKey(i);
    }

    _hotkeys.clear();

    // Re-register all current hotkeys.
    for (const auto& [keyChord, cmd] : _app.Logic().GlobalHotkeys())
    {
        if (auto summonArgs = cmd.ActionAndArgs().Args().try_as<Settings::Model::GlobalSummonArgs>())
        {
            const auto index = gsl::narrow_cast<int>(_hotkeys.size());
            _registerHotKey(index, keyChord);
            _hotkeys.emplace_back(summonArgs);
        }
    }
}

#pragma endregion

#pragma region NotificationIcon

void WindowEmperor::_checkWindowsForNotificationIcon()
{
    // We need to check some conditions to show the notification icon.
    //
    // * If there's a Quake window somewhere, we'll want to keep the
    //   notification icon.
    // * There's two settings - MinimizeToNotificationArea and
    //   AlwaysShowNotificationIcon. If either one of them are true, we want to
    //   make sure there's a notification icon.
    //
    // If both are false, we want to remove our icon from the notification area.
    // When we remove our icon from the notification area, we'll also want to
    // re-summon any hidden windows, but right now we're not keeping track of
    // who's hidden, so just summon them all. Tracking the work to do a "summon
    // all minimized" in GH#10448
    //
    // To avoid races between us thinking the settings updated, and the windows
    // themselves getting the new settings, only ask the app logic for the
    // RequestsTrayIcon setting value, and combine that with the result of each
    // window (which won't change during a settings reload).
    const auto globals = _app.Logic().Settings().GlobalSettings();
    auto needsIcon = globals.AlwaysShowNotificationIcon() || globals.MinimizeToNotificationArea();
    if (!needsIcon)
    {
        for (const auto& host : _windows)
        {
            needsIcon |= host->Logic().IsQuakeWindow();
        }
    }

    if (_notificationIconShown == needsIcon)
    {
        return;
    }

    if (needsIcon)
    {
        Shell_NotifyIconW(NIM_ADD, &_notificationIcon);
        Shell_NotifyIconW(NIM_SETVERSION, &_notificationIcon);
    }
    else
    {
        Shell_NotifyIconW(NIM_DELETE, &_notificationIcon);
        // If we no longer want the tray icon, but we did have one, then quick
        // re-summon all our windows, so they don't get lost when the icon
        // disappears forever.
        _summonAllWindows();
    }

    _notificationIconShown = needsIcon;
}

#pragma endregion
