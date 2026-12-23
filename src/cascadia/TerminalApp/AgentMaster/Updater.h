// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — the in-app auto-updater (header-only, plain Win32; no WinRT, no engine-lib deps,
// exactly like ProfileBootstrap.h). It checks the GitHub Releases of Nucs/Agentmaster for a newer
// version, prompts the user (Update now / Postpone [next restart · tomorrow 08:00 · 3·7·30 days · skip])
// in a dark window of its own that shows the RELEASE NOTES beside the choices — a tab per release on the
// user's channel, rendered from GitHub's Markdown into HTML by cmark and shown in WebView2, plain text
// where WebView2 cannot run (UPDATER.md "The prompt window"; the two PARTS included at this file's end:
// UpdaterReleaseNotes.h, UpdaterPromptWindow.h) — with the Win32 TaskDialog as its fallback,
// and — on Update — materializes the installer script into the active
// profile dir (am-update.ps1 + a tiny am-update.cmd launcher) and runs it detached to download +
// cert-trust + Add-AppxPackage the new .msixbundle and relaunch. A PORTABLE copy (unpackaged +
// the `.portable` marker — IsPortableUpdateTarget) updates IN PLACE instead: the SAME script in
// -Portable mode downloads the release's arch-matched portable ZIP and swaps the unzip's binaries
// while preserving the exe-side user state (settings\ + profile\ + profile.path), then relaunches
// the app exe; its current version reads from the exe-side `.am-version` stamp the zip
// ships (CurrentInstallVersion). The script (am-update.ps1) is the
// REAL file at src/cascadia/TerminalApp/AgentMaster/am-update.ps1, compiled into the app exe
// (Agentmaster.exe) as the AM_UPDATE_PS1 RT_RCDATA resource and READ FROM THE BINARY here (FindResource/LoadResource)
// — never fetched from GitHub, and never read/copied/opened as a loose file on disk. The same script
// also performs an UNINSTALL (LaunchUninstaller -> am-update.ps1 -Uninstall). It mirrors
// tools\Install-Agentmaster.ps1's install core + recovery (VCLibs dependency; removing a conflicting
// "already installed"/unpackaged registration that blocks deployment, 0x80073CFB).
//
// Included by BOTH the WindowsTerminal EXE (the startup pre-restoration check — it asks BEFORE the
// "Reopen your N windows?" prompt) AND TerminalApp.dll's Settings cog ("Check for updates" button +
// the "vX.Y.Z available!" label). That dual use is WHY this is header-only + pure Win32: the EXE
// links TerminalApp.dll, not the TerminalAppLib static lib, so it cannot call the engine's JSON /
// settings helpers — but it CAN include this header (and Json.h, which is itself header-only) just
// as it includes ProfileBootstrap.h.
//
// Persisted update state lives as four keys INSIDE settings.json (the active profile) — and
// settings.json is the engine's ENVELOPE `{version: 1, settings: {...}}` (Persistence.cpp
// SerializeAppSettings), so the keys live NESTED under "settings", never at the top level (a
// top-level key is silently DROPPED by the next engine save, which rebuilds the envelope from the
// AppSettings struct — the original schema-mismatch bug that blinded the startup/hourly checks):
//   allowUpdatePrerelease (bool)        — the cog's "Allow updating to pre-release versions" toggle
//                                         (INSTANT-APPLY: the switch itself RMWs it on flip — no Save).
//   allowUpdateNightly (bool)           — the cog's NIGHTLY opt-in (warning-gated). A nightly is an
//                                         unstable development build whose tag CONTAINS "nightly"
//                                         (e.g. v0.6.10-prerelease-nightly, published as a GitHub
//                                         prerelease); it is ALWAYS skipped — even with the
//                                         pre-release toggle on — unless this is set (IsNightlyTag /
//                                         ReleaseAllowedOnChannel). Same INSTANT-APPLY RMW.
//   updateSkippedVersion (string tag)   — "Skip this version" -> never re-prompt for that exact tag.
//   updatePostponedUntilUnixMs (number) — "Postpone N days" -> no check / no prompt until this time.
// skip/postpone are written by THIS module via a freshest-disk JSON read-modify-write INTO the
// envelope (so the EXE can write them too without linking the engine); AppSettings carries all four
// fields, so the engine round-trips them and the cog's Save preserves them from disk (the
// summaryPanel idiom). "Remind me next restart" persists NOTHING durable — it latches a process-scoped
// declined-this-run marker (kDeclinedEnvVar) that silences the startup + hourly checks ENTIRELY
// (pre-network presence gate: no query, no prompt, even for a newer release published mid-run)
// until the NEXT LAUNCH, which always asks again (RunStartupUpdateCheck clears an inherited latch);
// the cog's explicit "Check for updates" stays fully live. A launch within 20 minutes of the previous
// run — a restart, a swap, a crash's relaunch — offers no update at all (the owner's rule of 2026-11-16):
// the app keeps <profile>\last-seen-running.json fresh every minute and marks it closed at a normal
// close (RunningStampKeeper), and the startup check reads the previous run's copy first (section
// "quiet after a restart"); the hourly check and the cog's are unaffected. Every check/prompt/decision logs an
// "[update]" line to the profile's hooks.log (LogUpdate — the EXE-safe twin of the engine's
// AppendStateLog), and NO catch swallows silently: every guard either logs, or is itself the
// logger / a logger-failed nested catch (each annotated as such at the site).

#pragma once

#include <windows.h>
#include <winhttp.h>
#include <commctrl.h>
#include <shellapi.h>
#include <appmodel.h>

#include <algorithm> // std::all_of (ConsumeRestartedAfterUpdateMarker)
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional> // ShowUpdatePromptWindow's answer (nothing: the TaskDialog shows instead)
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Json.h"
#include "ProfileBootstrap.h"
#include "DialogEcho.h" // the update prompt is echoed to the caller's console like every dialog (CLI.md §2b)

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

namespace Agentmaster::Updater
{
    // The published RELEASE identity (stable: the PFN hash derives from Publisher CN=Agentmaster;
    // mirrors Install-Agentmaster.ps1's constants). ONLY the release family is ever published to
    // GitHub, so the updater always installs + relaunches the release package — a dev install that
    // runs the check therefore "graduates" to the release. The repo + API host are constants too.
    inline constexpr const wchar_t* kRepo = L"Nucs/Agentmaster";
    inline constexpr const wchar_t* kApiHost = L"api.github.com";
    inline constexpr const wchar_t* kReleaseAumid = L"Agentmaster_56k4f06dsfp9r!App";
    inline constexpr const wchar_t* kReleaseFamily = L"Agentmaster_56k4f06dsfp9r";
    inline constexpr const wchar_t* kReleasesPage = L"https://github.com/Nucs/Agentmaster/releases";

    // The portable-zip asset suffix for THIS binary's architecture (release assets:
    // Agentmaster_<ver>_x64.zip / _arm64.zip). COMPILE-TIME on purpose — a portable update
    // replaces the very binaries running this code, so the zip must match THEM (an x64 copy
    // deliberately run under ARM64 emulation stays x64).
#if defined(_M_ARM64)
    inline constexpr const wchar_t* kPortableZipSuffix = L"_arm64.zip";
#else
    inline constexpr const wchar_t* kPortableZipSuffix = L"_x64.zip";
#endif

    // Defined in the observability section below; declared first so EVERY function in this header —
    // incl. the version gates and the detail:: file helpers — can trace its own failures (POLICY:
    // no catch swallows without a log — every guard either logs or is itself the logger / a
    // logger-failed nested catch, annotated as such).
    inline void LogUpdate(const std::wstring& stateDir, const std::wstring& msg);

    // ============================ version ============================

    struct Version
    {
        int major{ 0 }, minor{ 0 }, patch{ 0 }, build{ 0 };
    };

    // Parse "vX.Y.Z" / "X.Y.Z" / "X.Y.Z.W" / "X.Y.Z-beta" — a leading 'v'/'V' and a trailing
    // non-numeric suffix (e.g. "-beta") are tolerated; missing parts default to 0.
    inline Version ParseVersion(std::wstring_view s)
    {
        Version v;
        size_t i = 0;
        while (i < s.size() && !(s[i] >= L'0' && s[i] <= L'9'))
        {
            ++i; // skip a leading 'v'/'V' / spaces
        }
        int idx = 0, acc = 0;
        bool any = false;
        auto store = [&](int value) {
            switch (idx)
            {
            case 0: v.major = value; break;
            case 1: v.minor = value; break;
            case 2: v.patch = value; break;
            case 3: v.build = value; break;
            default: break;
            }
        };
        // Component cap: a degenerate/hostile tag ("v99999999999.0.0") must not overflow the int
        // accumulator (signed overflow is UB — a garbage/negative component would corrupt every
        // later CompareVersion). Real versions are tiny; clamping preserves ordering semantics.
        constexpr int kMaxComponent = 100000000; // 1e8: acc < 1e8 ⇒ acc*10+9 ≤ 1e9+9 < INT_MAX (no overflow)
        for (; i < s.size(); ++i)
        {
            const wchar_t c = s[i];
            if (c >= L'0' && c <= L'9')
            {
                acc = acc < kMaxComponent ? acc * 10 + static_cast<int>(c - L'0') : kMaxComponent;
                any = true;
            }
            else if (c == L'.')
            {
                store(any ? acc : 0);
                ++idx;
                acc = 0;
                any = false;
                if (idx > 3)
                {
                    break;
                }
            }
            else
            {
                break; // stop at the first non-numeric, non-dot char (e.g. "-beta")
            }
        }
        if (idx <= 3)
        {
            store(any ? acc : 0);
        }
        return v;
    }

    // -1 / 0 / 1 over major.minor.patch (the tag is X.Y.Z; the manifest stamps X.Y.Z.0 — the 4th
    // part is build metadata and never participates in "is a newer release available?").
    inline int CompareVersion(const Version& a, const Version& b)
    {
        if (a.major != b.major)
        {
            return a.major < b.major ? -1 : 1;
        }
        if (a.minor != b.minor)
        {
            return a.minor < b.minor ? -1 : 1;
        }
        if (a.patch != b.patch)
        {
            return a.patch < b.patch ? -1 : 1;
        }
        return 0;
    }

    inline std::wstring VersionToString(const Version& v)
    {
        return std::to_wstring(v.major) + L"." + std::to_wstring(v.minor) + L"." + std::to_wstring(v.patch);
    }

    // The running package's manifest version, or {0,0,0,0} when unpackaged (so an unpackaged run
    // treats every release as newer — harmless, since the startup auto-check is gated off it).
    // No-throw: called from unguarded UI paths (the cog) — zeros are the safe default.
    inline Version CurrentPackageVersion()
    {
        Version v;
        try
        {
            UINT32 bufLen = 0;
            const LONG rc = ::GetCurrentPackageId(&bufLen, nullptr);
            if (rc != ERROR_INSUFFICIENT_BUFFER || bufLen == 0)
            {
                return v;
            }
            std::vector<BYTE> buf(bufLen);
            if (::GetCurrentPackageId(&bufLen, buf.data()) != ERROR_SUCCESS)
            {
                return v;
            }
            const auto* id = reinterpret_cast<const PACKAGE_ID*>(buf.data());
            v.major = id->version.Major;
            v.minor = id->version.Minor;
            v.patch = id->version.Build; // PACKAGE_VERSION: Major.Minor.Build.Revision == X.Y.Z.W
            v.build = id->version.Revision;
        }
        catch (...)
        {
            v = Version{};
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"package-version read CRASHED (0.0.0 assumed)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
        return v;
    }

    // No-throw: gate helpers must never take down a caller (Profiles resolution allocates).
    inline bool IsPackaged()
    {
        try
        {
            return !Profiles::PackageFamilyName().empty();
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"packaged-state read CRASHED (assuming unpackaged)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    // True when THIS run should be updated IN PLACE as a PORTABLE folder: unpackaged + the
    // exe-side `.portable` marker (the release zip). "Update now" then swaps the unzip's binaries
    // with the release's portable ZIP instead of installing the MSIX bundle — which would create a
    // SEPARATE packaged install BESIDE the portable, not update it. No-throw gate helper.
    inline bool IsPortableUpdateTarget()
    {
        try
        {
            return !IsPackaged() && Profiles::IsPortableInstall();
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"portable-target read CRASHED (assuming not portable)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    // ============================ small helpers ============================

    namespace detail
    {
        // The directory holding `path` — where that file's hooks.log lives, for the file helpers'
        // failure traces ("" when path has no separator; LogUpdate no-ops on "").
        inline std::wstring DirOfPath(const std::wstring& path)
        {
            const size_t at = path.find_last_of(L"\\/");
            return at == std::wstring::npos ? std::wstring{} : path.substr(0, at);
        }
        inline std::wstring GetEnv(const wchar_t* name)
        {
            const DWORD need = ::GetEnvironmentVariableW(name, nullptr, 0);
            if (need == 0)
            {
                return {};
            }
            std::wstring v(need, L'\0');
            const DWORD got = ::GetEnvironmentVariableW(name, v.data(), need);
            v.resize(got);
            return v;
        }

        inline std::wstring Utf8ToWide(std::string_view s)
        {
            if (s.empty())
            {
                return {};
            }
            const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
            if (n <= 0)
            {
                return {};
            }
            std::wstring out(static_cast<size_t>(n), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
            return out;
        }

        inline std::string WideToUtf8(std::wstring_view s)
        {
            if (s.empty())
            {
                return {};
            }
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
            if (n <= 0)
            {
                return {};
            }
            std::string out(static_cast<size_t>(n), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
            return out;
        }

        inline bool EndsWithNoCase(std::wstring_view s, std::wstring_view suffix)
        {
            if (s.size() < suffix.size())
            {
                return false;
            }
            const size_t off = s.size() - suffix.size();
            for (size_t i = 0; i < suffix.size(); ++i)
            {
                wchar_t a = s[off + i];
                wchar_t b = suffix[i];
                if (a >= L'A' && a <= L'Z')
                {
                    a = static_cast<wchar_t>(a - L'A' + L'a');
                }
                if (b >= L'A' && b <= L'Z')
                {
                    b = static_cast<wchar_t>(b - L'A' + L'a');
                }
                if (a != b)
                {
                    return false;
                }
            }
            return true;
        }

        inline void ReplaceAll(std::wstring& s, std::wstring_view tok, std::wstring_view val)
        {
            if (tok.empty())
            {
                return;
            }
            for (size_t at = s.find(tok); at != std::wstring::npos; at = s.find(tok, at + val.size()))
            {
                s.replace(at, tok.size(), val);
            }
        }

        // ATOMIC write — the engine's Persistence::WriteAllUtf8 recipe (temp sibling + FlushFileBuffers
        // + MoveFileExW REPLACE_EXISTING|WRITE_THROUGH), which this EXE-safe module cannot call. The
        // settings.json RMW below rides this, so a crash/power loss mid-write can never leave the user's
        // whole settings file torn/truncated (the old truncate-in-place ofstream could); a reader sees
        // either the whole old file or the whole new one. The installer scripts ride it too (harmless).
        inline bool WriteFileUtf8(const std::wstring& path, std::wstring_view content)
        {
            try
            {
                const auto bytes = WideToUtf8(content);
                // Per-thread temp name so two concurrent writers of one target never collide; same
                // directory as the target so the rename is a same-volume (atomic) metadata move.
                const std::wstring tmp = path + L".tmp." + std::to_wstring(::GetCurrentThreadId());
                const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    LogUpdate(DirOfPath(path), L"file-write FAILED (temp open): " + path);
                    return false;
                }
                DWORD wrote = 0;
                const BOOL ok = bytes.empty() ? TRUE : ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
                if (ok)
                {
                    ::FlushFileBuffers(h); // best-effort: data on the platter BEFORE the rename commits
                }
                ::CloseHandle(h);
                if (!ok || wrote != bytes.size())
                {
                    ::DeleteFileW(tmp.c_str());
                    LogUpdate(DirOfPath(path), L"file-write FAILED (incomplete): " + path);
                    return false;
                }
                if (!::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                {
                    ::DeleteFileW(tmp.c_str()); // the old file stays fully intact on failure
                    LogUpdate(DirOfPath(path), L"file-write FAILED (atomic replace): " + path);
                    return false;
                }
                return true;
            }
            catch (...)
            {
                try
                {
                    LogUpdate(DirOfPath(path), L"file-write CRASHED (exception): " + path);
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
                return false;
            }
        }

        inline std::wstring ReadFileWide(const std::wstring& path)
        {
            try
            {
                std::ifstream in{ std::filesystem::path{ path }, std::ios::binary };
                if (!in)
                {
                    return {}; // a MISSING file is the normal first-run case — deliberately unlogged
                }
                const std::string bytes{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
                return Utf8ToWide(bytes);
            }
            catch (...)
            {
                // A genuine exception (not file-absence, which early-returns above) — trace it.
                try
                {
                    LogUpdate(DirOfPath(path), L"file-read CRASHED (exception): " + path);
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
                return {};
            }
        }

        // Agentmaster (PERSISTENCE.md §15 / §17): read a file for a READ-MODIFY-WRITE, telling a missing file from one that
        // exists but cannot be read. ReadFileWide answers "" for both — an ifstream cannot open a file another program holds
        // (an antivirus scan, a sync client, a backup) — and a read-modify-write that takes that "" for "no settings yet"
        // writes an update-keys-only skeleton over the user's whole settings.json. A transient error (a sharing or lock
        // violation, access denied while a file is being replaced) is retried for ~400 ms first, like the engine's state
        // reader; FILE_SHARE_DELETE, so this read is never why a writer's atomic rename fails.
        //   path       - the file.
        //   unreadable - receives true when the file exists but could not be read (or is over 64 MB, no settings file).
        //   returns    - the text ("" when the file is missing or unreadable; `unreadable` tells which).
        // Never throws (an allocation failure reads as unreadable, so the caller writes nothing).
        inline std::wstring ReadFileWideForUpdate(const std::wstring& path, bool& unreadable) noexcept
        {
            unreadable = false;
            try
            {
                const ULONGLONG deadline = ::GetTickCount64() + 400;
                for (;;)
                {
                    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                                   FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (h == INVALID_HANDLE_VALUE)
                    {
                        const DWORD error = ::GetLastError();
                        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
                        {
                            return {}; // missing: the normal first-run case
                        }
                        const bool transient = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
                        if (!transient || ::GetTickCount64() + 50 > deadline)
                        {
                            unreadable = true;
                            return {};
                        }
                        ::Sleep(50);
                        continue;
                    }
                    LARGE_INTEGER size{};
                    std::string bytes;
                    bool ok = ::GetFileSizeEx(h, &size) && size.QuadPart >= 0 && size.QuadPart <= (64ll << 20);
                    if (ok)
                    {
                        bytes.resize(static_cast<size_t>(size.QuadPart));
                        size_t off = 0;
                        while (off < bytes.size())
                        {
                            DWORD got = 0;
                            if (!::ReadFile(h, bytes.data() + off, static_cast<DWORD>(bytes.size() - off), &got, nullptr))
                            {
                                ok = false;
                                break;
                            }
                            if (got == 0)
                            {
                                break; // the file shrank while it was read: what was read is what it holds now
                            }
                            off += got;
                        }
                        bytes.resize(off);
                    }
                    ::CloseHandle(h);
                    if (!ok)
                    {
                        unreadable = true;
                        return {};
                    }
                    return Utf8ToWide(bytes); // a UTF-8 BOM arrives as U+FEFF, which json::Parse skips
                }
            }
            catch (...)
            {
                unreadable = true; // no evidence of what the file holds: the caller must not write over it
                return {};
            }
        }

        // Read an embedded RT_RCDATA resource (UTF-8 bytes) into a wide string. The installer payload
        // (am-update.ps1) is baked into the app exe as the AM_UPDATE_PS1 resource — the REAL
        // .ps1 file, compiled in, so it is read from the binary at runtime and never shipped/opened as
        // a loose file. Both callers (the EXE startup check AND the DLL-hosted cog) run inside the
        // app exe process, so the process module (GetModuleHandleW(nullptr)) carries it;
        // we also fall back to the module this inline code is linked into, for robustness.
        inline std::wstring LoadResourceTextUtf8(const wchar_t* resName)
        {
            try
            {
                const auto readFrom = [resName](HMODULE mod) -> std::wstring {
                    if (!mod)
                    {
                        return {};
                    }
                    const HRSRC res = ::FindResourceW(mod, resName, RT_RCDATA);
                    if (!res)
                    {
                        return {};
                    }
                    const HGLOBAL loaded = ::LoadResource(mod, res);
                    const DWORD sz = ::SizeofResource(mod, res);
                    const void* ptr = loaded ? ::LockResource(loaded) : nullptr;
                    if (!ptr || sz == 0)
                    {
                        return {};
                    }
                    return Utf8ToWide(std::string_view{ reinterpret_cast<const char*>(ptr), sz });
                };
                if (std::wstring s = readFrom(::GetModuleHandleW(nullptr)); !s.empty())
                {
                    return s;
                }
                HMODULE self{};
                ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCWSTR>(&LoadResourceTextUtf8),
                                     &self);
                return readFrom(self);
            }
            catch (...)
            {
                // Missing/unreadable resource reads as absent — callers refuse-and-log the semantic
                // consequence ("REFUSED, resource missing"); this traces the raw exception itself.
                try
                {
                    LogUpdate(Profiles::ResolveProfileDir(), std::wstring{ L"resource read CRASHED (exception): " } + (resName ? resName : L"(null)"));
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
                return {};
            }
        }
    }

    // ============================ install-version resolution ============================

    // The version STAMPED next to a portable copy's exe: <exeDir>\.am-version — one numeric line
    // ("0.7.1.0"), shipped inside the release zip (New-UnpackagedTerminalDistribution.ps1 writes
    // it beside the .portable marker) and rewritten by both installers (Install-Agentmaster.ps1
    // and am-update.ps1's -Portable mode). {0,0,0,0} when absent/unreadable — a pre-stamp zip then
    // reads as older-than-everything, so its first check offers the newest release, whose in-place
    // update lays the stamp down (self-healing adoption).
    inline Version PortableVersionFromDir(const std::wstring& exeDir)
    {
        try
        {
            if (exeDir.empty())
            {
                return Version{};
            }
            // ParseVersion skips leading non-digits and stops at the first non-numeric char, so a
            // BOM/whitespace-wrapped or CRLF-terminated stamp parses clean.
            return ParseVersion(detail::ReadFileWide(exeDir + L"\\.am-version"));
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L".am-version read CRASHED (0.0.0 assumed)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return Version{};
        }
    }

    // The version of THIS install — what "is a newer release available?" compares against:
    // packaged → the package identity version; a PORTABLE copy → the exe-side .am-version stamp;
    // any other unpackaged run → {0,0,0,0} (the updater channel excludes those anyway).
    inline Version CurrentInstallVersion()
    {
        if (IsPackaged())
        {
            return CurrentPackageVersion();
        }
        if (IsPortableUpdateTarget())
        {
            try
            {
                return PortableVersionFromDir(Profiles::detail::ExeDirPath());
            }
            catch (...)
            {
                try
                {
                    LogUpdate(Profiles::ResolveProfileDir(), L"portable version read CRASHED (0.0.0 assumed)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
        }
        return Version{};
    }

    // Epoch milliseconds (FILETIME is 100ns since 1601; Unix epoch is +11644473600s).
    inline long long NowUnixMs()
    {
        FILETIME ft{};
        ::GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        constexpr unsigned long long kEpochDiff100ns = 116444736000000000ULL;
        const unsigned long long t = u.QuadPart - kEpochDiff100ns;
        return static_cast<long long>(t / 10000ULL);
    }

    // The hour "Remind me tomorrow" lands on: the start of the next working day, local time.
    constexpr int kPostponeMorningHour = 8;

    // A LOCAL wall-clock SYSTEMTIME -> epoch ms (the inverse of the GetLocalTime path). Returns
    // false when the timezone conversion is unavailable, so callers can degrade honestly rather
    // than persist a garbage instant.
    inline bool LocalSystemTimeToUnixMs(const SYSTEMTIME& local, long long& outMs)
    {
        SYSTEMTIME utc{};
        FILETIME ft{};
        if (!::TzSpecificLocalTimeToSystemTime(nullptr, &local, &utc) || !::SystemTimeToFileTime(&utc, &ft))
        {
            return false;
        }
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        constexpr unsigned long long kEpochDiff100ns = 116444736000000000ULL;
        outMs = static_cast<long long>((u.QuadPart - kEpochDiff100ns) / 10000ULL);
        return true;
    }

    // "Tomorrow" == the NEXT local `hour`:00, NOT now + 24h. A rolling 24h window re-asks at
    // whatever hour you happened to click — press it at 23:40 and it interrupts you at 23:40
    // tomorrow, the worst moment of the day — whereas "the next 08:00" lands where the decision
    // actually belongs: the start of the next working day. The next-OCCURRENCE rule also does the
    // right thing in the small hours (click it at 02:00 and the coming 08:00 IS the morning you
    // meant), so the span is always within (0, 24h].
    //
    // DST-safe by construction: the +1 day step is taken on the LOCAL wall clock (08:00 stays
    // 08:00 across a shift) and local -> UTC is applied AFTER, at that date's real offset. If the
    // timezone conversion is unavailable at either step it falls back to now + 24h, and a final
    // belt guarantees a strictly-future instant — a postpone must never resolve to "now" (which
    // would re-prompt on the next hourly tick, reading as if the choice was ignored).
    // outLocalMorning (optional) receives the resolved LOCAL wall-clock time; it stays zeroed on
    // the fallback path.
    inline long long NextLocalMorningUnixMs(int hour = kPostponeMorningHour, SYSTEMTIME* outLocalMorning = nullptr)
    {
        constexpr long long kDayMs = 24LL * 60 * 60 * 1000;
        const long long now = NowUnixMs();
        if (outLocalMorning)
        {
            *outLocalMorning = SYSTEMTIME{};
        }

        SYSTEMTIME target{};
        ::GetLocalTime(&target);
        target.wHour = static_cast<WORD>(hour);
        target.wMinute = 0;
        target.wSecond = 0;
        target.wMilliseconds = 0;

        long long ms = 0;
        if (!LocalSystemTimeToUnixMs(target, ms))
        {
            return now + kDayMs;
        }
        if (ms <= now)
        {
            // Already past today's hour: step the LOCAL date forward one day. SYSTEMTIME has no
            // arithmetic, so round-trip through FILETIME ticks — legal here precisely because both
            // ends are the same local wall clock (no UTC conversion is involved in the step).
            FILETIME localTicks{};
            if (!::SystemTimeToFileTime(&target, &localTicks))
            {
                return now + kDayMs;
            }
            ULARGE_INTEGER u{};
            u.LowPart = localTicks.dwLowDateTime;
            u.HighPart = localTicks.dwHighDateTime;
            u.QuadPart += 24ULL * 60 * 60 * 10000000ULL; // one day in 100ns ticks
            localTicks.dwLowDateTime = u.LowPart;
            localTicks.dwHighDateTime = u.HighPart;
            if (!::FileTimeToSystemTime(&localTicks, &target) || !LocalSystemTimeToUnixMs(target, ms))
            {
                return now + kDayMs;
            }
        }
        if (ms <= now)
        {
            return now + kDayMs; // belt: never postpone to the past/present
        }
        if (outLocalMorning)
        {
            *outLocalMorning = target;
        }
        return ms;
    }

    // ============================ observability ============================

    // Append one "[update] …" line to the profile's hooks.log — the SAME file, local-time stamp
    // format ([HH:MM:SS.mmm]) and whole-line-per-write discipline as the engine's AppendStateLog,
    // which this module cannot call (the EXE links TerminalApp.dll, not the engine lib). One
    // FILE_APPEND_DATA WriteFile per line keeps records intact against the engine's concurrent
    // appends (append-mode writes serialize per-write). Best-effort, never throws — an update trace
    // must never break an update. This is what makes the hourly autocheck VERIFIABLE from the log
    // (one line per tick), previously a fully silent path.
    inline void LogUpdate(const std::wstring& stateDir, const std::wstring& msg)
    {
        try
        {
            if (stateDir.empty())
            {
                return;
            }
            const std::wstring path = stateDir + L"\\hooks.log";
            const HANDLE h = ::CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return;
            }
            SYSTEMTIME st{};
            ::GetLocalTime(&st);
            wchar_t stamp[24];
            ::swprintf(stamp, 24, L"[%02u:%02u:%02u.%03u] ", static_cast<unsigned>(st.wHour), static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond), static_cast<unsigned>(st.wMilliseconds));
            const std::string bytes = detail::WideToUtf8(std::wstring{ stamp } + L"[update] " + msg + L"\n");
            DWORD wrote = 0;
            ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
            ::CloseHandle(h);
        }
        catch (...)
        {
            // this IS the logger — a trace that can't be written has nowhere left to go
        }
    }

    // A short human span for the postpone-gate log line: "3d2h" / "5h10m" / "42m".
    inline std::wstring FormatSpanShort(long long ms)
    {
        if (ms < 0)
        {
            ms = 0;
        }
        const long long mins = ms / 60000;
        const long long days = mins / (24 * 60);
        const long long hours = (mins / 60) % 24;
        const long long rem = mins % 60;
        if (days > 0)
        {
            return std::to_wstring(days) + L"d" + (hours > 0 ? std::to_wstring(hours) + L"h" : L"");
        }
        if (hours > 0)
        {
            return std::to_wstring(hours) + L"h" + (rem > 0 ? std::to_wstring(rem) + L"m" : L"");
        }
        return std::to_wstring(rem) + L"m";
    }

    // ============================ GitHub check ============================

    // A NIGHTLY is an unstable development build — a tier BELOW pre-release: published as a GitHub
    // prerelease, but its TAG carries "nightly" (the naming contract, e.g. "v0.6.10-prerelease-nightly";
    // matched case-insensitively by CONTAINS). The TAG is the authoritative signal — the prerelease
    // flag only says "not stable", the tag says "nightly" — so a nightly is recognized even if a
    // publish forgot the prerelease checkbox. Nightlies are ALWAYS skipped by every check (startup /
    // hourly / cog) unless the user opted in via the cog's warning-gated nightly switch
    // (allowUpdateNightly), which is ORTHOGONAL to the pre-release opt-in: nightly ON alone offers
    // nightlies + stable, pre-release ON alone offers betas + stable, both ON offers everything.
    // NOTE for publishers: CompareVersion is numeric major.minor.patch — a nightly must BUMP the
    // patch past the installed version to ever be offered (v0.6.10-…-nightly reads as 0.6.10).
    inline bool IsNightlyTag(std::wstring_view tag)
    {
        constexpr std::wstring_view needle = L"nightly";
        if (tag.size() < needle.size())
        {
            return false;
        }
        for (size_t i = 0; i + needle.size() <= tag.size(); ++i)
        {
            size_t j = 0;
            for (; j < needle.size(); ++j)
            {
                wchar_t c = tag[i + j];
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
                if (c != needle[j])
                {
                    break;
                }
            }
            if (j == needle.size())
            {
                return true;
            }
        }
        return false;
    }

    // Channel eligibility for ONE release: stable is always offered; a NIGHTLY (by tag — see
    // IsNightlyTag) only under the nightly opt-in, REGARDLESS of the prerelease flag/opt-in; any
    // other prerelease only under the pre-release opt-in. Drafts are excluded by the callers (the
    // list scan skips them; /releases/latest never returns one). Pure — unit-tested in the harness.
    inline bool ReleaseAllowedOnChannel(std::wstring_view tag, bool isPrerelease, bool allowPrerelease, bool allowNightly)
    {
        if (IsNightlyTag(tag))
        {
            return allowNightly;
        }
        return !isPrerelease || allowPrerelease;
    }

    struct UpdateInfo
    {
        bool checked{ false }; // the network round-trip completed + parsed (regardless of result)
        bool available{ false }; // a strictly-newer release exists (latest > current, by major.minor.patch)
        bool installable{ false }; // the release carries BOTH a .msixbundle and a .cer asset
        std::wstring error; // a short human note when the check failed / found nothing
        std::wstring currentVersionStr; // "0.4.1"
        std::wstring latestTag; // "v0.4.3" (the GitHub tag verbatim)
        std::wstring latestVersionStr; // "0.4.3" (tag without a leading v)
        Version latest;
        bool isPrerelease{ false };
        bool isNightly{ false }; // tag contains "nightly" (IsNightlyTag) — an unstable development build; offered only under the nightly opt-in
        std::wstring bundleUrl; // .msixbundle browser_download_url
        std::wstring bundleSha256; // the bundle asset's "sha256:<hex>" digest (when GitHub provides it) — verified by am-update.ps1
        std::wstring cerUrl; // .cer browser_download_url
        bool portableInstallable{ false }; // the release carries a portable zip for THIS binary's arch (kPortableZipSuffix)
        std::wstring zipUrl; // the arch-matched portable-zip browser_download_url (the -Portable update's payload)
        std::wstring zipSha256; // that asset's "sha256:<hex>" digest (when GitHub provides it) — verified by am-update.ps1
        std::wstring notes; // release body (Markdown): the prompt window's notes column shows it at once, before the release list arrives (UpdaterReleaseNotes.h)
        std::wstring htmlUrl; // release page (changelog) — .../releases/tag/<tag>; "What's new" / "Update's changelog" open this
    };

    // Whether "Update now" can actually INSTALL for THIS install: a portable target needs the
    // arch-matched zip asset, everything else the .msixbundle + .cer pair. The mode routing lives
    // here — NOT in ParseReleaseObj — so the parse stays pure (the harness pins it with no
    // exe-dir/marker dependency) and every consumer (the prompt copy, ApplyDecision, the log
    // lines, LaunchInstaller's gate) asks ONE predicate.
    inline bool InstallableForThisInstall(const UpdateInfo& info)
    {
        return IsPortableUpdateTarget() ? info.portableInstallable : info.installable;
    }

    // "v0.4.3" — always with a leading v, for display.
    inline std::wstring DisplayVersion(const UpdateInfo& info)
    {
        if (!info.latestTag.empty() && (info.latestTag[0] == L'v' || info.latestTag[0] == L'V'))
        {
            return info.latestTag;
        }
        return L"v" + (info.latestVersionStr.empty() ? VersionToString(info.latest) : info.latestVersionStr);
    }

    // The GitHub release page for a specific tag (the changelog FIXATED on that release, not the
    // generic /releases list): https://github.com/<repo>/releases/tag/v<X.Y.Z>. A leading 'v' is
    // ensured (our tags are vX.Y.Z). Used for the cog's "Current version changelog" link and as the
    // fallback for an update's page when the API didn't carry an html_url.
    inline std::wstring ReleasePageForTag(const std::wstring& tag)
    {
        std::wstring t = tag;
        if (!t.empty() && t[0] != L'v' && t[0] != L'V')
        {
            t = L"v" + t;
        }
        return std::wstring{ L"https://github.com/" } + kRepo + L"/releases/tag/" + t;
    }

    // The release page (changelog) for an update — the API's html_url (already a .../releases/tag/<tag>
    // page), else built from the tag.
    inline std::wstring ChangelogUrl(const UpdateInfo& info)
    {
        return !info.htmlUrl.empty() ? info.htmlUrl : ReleasePageForTag(info.latestTag);
    }

    // TaskDialog hyperlink handler: a clicked <a href="URL"> hands the URL in lParam — open it in the
    // default browser. Used by ShowUpdatePrompt's "What's new" link (TDF_ENABLE_HYPERLINKS).
    // No-throw: an exception must never unwind through comctl32's callback boundary (UB).
    inline HRESULT CALLBACK UpdatePromptCallback(HWND /*hwnd*/, UINT msg, WPARAM /*wParam*/, LPARAM lParam, LONG_PTR /*ref*/)
    {
        try
        {
            if (msg == TDN_HYPERLINK_CLICKED && lParam)
            {
                ::ShellExecuteW(nullptr, L"open", reinterpret_cast<PCWSTR>(lParam), nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"changelog link open CRASHED (exception)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
        return S_OK;
    }

    // A single HTTPS GET; returns the UTF-8 body bytes ("" on any failure), with a short note in
    // errOut. One timeout value governs each WinHTTP phase (resolve/connect/send/receive), so the
    // worst-case wall time is bounded — the startup caller relies on this to never wedge launch.
    //
    // `extraHeaders` defaults to the GitHub-API set this was written for (a User-Agent GitHub
    // REQUIRES, plus the v3 Accept), so every existing caller is byte-identical. It is a parameter
    // because the launch-model picker's "Specify a model..." prompt fetches the published model
    // catalogs through this SAME function (ModelCatalog.h) — Anthropic's needs `x-api-key` +
    // `anthropic-version` — and a second hand-rolled WinHTTP GET elsewhere in the tree would be one
    // more place to get the handle-leak and bounded-timeout discipline below subtly wrong. Must be
    // CRLF-terminated per header, WinHTTP's format.
    inline std::string HttpsGet(const std::wstring& host,
                                const std::wstring& path,
                                DWORD timeoutMs,
                                std::wstring& errOut,
                                const std::wstring& extraHeaders = L"User-Agent: Agentmaster-Updater\r\nAccept: application/vnd.github+json\r\n")
    {
        std::string body;
        HINTERNET hSession = ::WinHttpOpen(L"Agentmaster-Updater/1.0",
                                           WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                           WINHTTP_NO_PROXY_NAME,
                                           WINHTTP_NO_PROXY_BYPASS,
                                           0);
        if (!hSession)
        {
            errOut = L"WinHttpOpen failed";
            return body;
        }
        ::WinHttpSetTimeouts(hSession, static_cast<int>(timeoutMs), static_cast<int>(timeoutMs), static_cast<int>(timeoutMs), static_cast<int>(timeoutMs));
        HINTERNET hConnect = ::WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!hConnect)
        {
            errOut = L"WinHttpConnect failed";
            ::WinHttpCloseHandle(hSession);
            return body;
        }
        HINTERNET hRequest = ::WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                                  WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!hRequest)
        {
            errOut = L"WinHttpOpenRequest failed";
            ::WinHttpCloseHandle(hConnect);
            ::WinHttpCloseHandle(hSession);
            return body;
        }
        // The allocating section (headers string, chunk buffers, body growth) is guarded so a
        // bad_alloc mid-read can't UNWIND PAST the handle closes below — the three WinHTTP handles
        // would leak once per tick, forever. On an exception the partial body is discarded (a
        // truncated JSON must never parse as a real answer) and the closes still run.
        try
        {
            // GitHub requires a User-Agent; the v3 Accept header is good manners. (Both live in the
            // extraHeaders default above, so a caller that passes nothing behaves exactly as before.)
            const std::wstring headers = extraHeaders;
            BOOL ok = ::WinHttpSendRequest(hRequest,
                                           headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                           headers.empty() ? 0 : static_cast<DWORD>(-1),
                                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
            if (ok)
            {
                ok = ::WinHttpReceiveResponse(hRequest, nullptr);
            }
            if (ok)
            {
                DWORD status = 0, slen = sizeof(status);
                ::WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
                if (status >= 200 && status < 300)
                {
                    for (;;)
                    {
                        DWORD avail = 0;
                        if (!::WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0)
                        {
                            break;
                        }
                        std::string chunk(avail, '\0');
                        DWORD read = 0;
                        if (!::WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0)
                        {
                            break;
                        }
                        body.append(chunk.data(), read);
                    }
                }
                else
                {
                    errOut = L"HTTP status " + std::to_wstring(status);
                }
            }
            else
            {
                errOut = L"request failed (" + std::to_wstring(::GetLastError()) + L")";
            }
        }
        catch (...)
        {
            body.clear();
            try
            {
                errOut = L"exception during read"; // surfaced by the caller's "check failed: …" log line
            }
            catch (...)
            {
                // even the error string failed to build (alloc exhaustion) — terminal swallow
            }
        }
        ::WinHttpCloseHandle(hRequest);
        ::WinHttpCloseHandle(hConnect);
        ::WinHttpCloseHandle(hSession);
        return body;
    }

    // Defense-in-depth on the asset URLs: the installer DOWNLOADS AND EXECUTES what these point at
    // (am-update.ps1 fetches the bundle, trusts the cer, Add-AppxPackage), so only OUR repo's own
    // release-download URLs are ever accepted — https://github.com/<kRepo>/releases/download/…,
    // exactly what the GitHub API emits for a release asset. The TLS channel to api.github.com
    // already authenticates the JSON; this is the belt should that channel ever be intercepted or
    // the parse confused — a foreign URL simply reads as "no installable assets" (the prompt then
    // links to the releases page instead of silently installing from elsewhere).
    inline bool IsTrustedAssetUrl(const std::wstring& url)
    {
        const std::wstring prefix = std::wstring{ L"https://github.com/" } + kRepo + L"/releases/download/";
        return url.size() > prefix.size() && url.compare(0, prefix.size(), prefix) == 0;
    }

    // Fill an UpdateInfo from one parsed release JSON object (tag/prerelease/body/url + the
    // .msixbundle + .cer assets), and decide `available` against the current version.
    inline void ParseReleaseObj(const json::Value& rel, const Version& cur, UpdateInfo& info)
    {
        info.latestTag = rel.StrAt(L"tag_name");
        info.isPrerelease = rel.BoolAt(L"prerelease", false);
        info.isNightly = IsNightlyTag(info.latestTag); // by TAG, not the prerelease flag (see IsNightlyTag)
        info.notes = rel.StrAt(L"body");
        info.htmlUrl = rel.StrAt(L"html_url");
        info.latest = ParseVersion(info.latestTag);
        {
            std::wstring t = info.latestTag;
            size_t i = 0;
            while (i < t.size() && (t[i] == L'v' || t[i] == L'V'))
            {
                ++i;
            }
            info.latestVersionStr = t.substr(i);
        }
        if (const auto* assets = rel.Find(L"assets"); assets && assets->type == json::Value::Type::Arr)
        {
            for (const auto& a : assets->arr)
            {
                const std::wstring name = a.StrAt(L"name");
                const std::wstring url = a.StrAt(L"browser_download_url");
                if (url.empty() || !IsTrustedAssetUrl(url))
                {
                    continue; // a non-own-repo download URL is never an installable asset (see IsTrustedAssetUrl)
                }
                if (detail::EndsWithNoCase(name, L".msixbundle"))
                {
                    info.bundleUrl = url;
                    info.bundleSha256 = a.StrAt(L"digest"); // "sha256:<hex>" when present (newer GitHub API), else "" -> no verify
                }
                else if (detail::EndsWithNoCase(name, L".cer"))
                {
                    info.cerUrl = url;
                }
                else if (detail::EndsWithNoCase(name, kPortableZipSuffix))
                {
                    // The portable payload for THIS binary's arch (Agentmaster_<ver>_x64.zip /
                    // _arm64.zip) — the other arch's zip never matches the compile-time suffix.
                    info.zipUrl = url;
                    info.zipSha256 = a.StrAt(L"digest");
                }
            }
        }
        info.installable = !info.bundleUrl.empty() && !info.cerUrl.empty();
        info.portableInstallable = !info.zipUrl.empty();
        info.available = CompareVersion(info.latest, cur) > 0;
    }

    // Query GitHub for the newest release ON THE USER'S CHANNEL. Either opt-in -> the list endpoint,
    // first non-draft release that ReleaseAllowedOnChannel admits (nightlies gated on allowNightly,
    // other prereleases on allowPrerelease — so a nightly at the top of the list is SKIPPED for a
    // prerelease-only user and the next eligible release is offered instead); neither opt-in ->
    // /releases/latest (excludes drafts AND prereleases). Synchronous, bounded by timeoutMs per
    // phase. Never throws. allowNightly deliberately has NO default: a defaulted bool before the
    // defaulted timeout would let a legacy 3-arg call's numeric timeout silently convert into the
    // flag — every caller must say what channel it wants.
    inline UpdateInfo CheckForUpdate(const Version& cur, bool allowPrerelease, bool allowNightly, DWORD timeoutMs = 6000)
    {
        UpdateInfo info;
        info.currentVersionStr = VersionToString(cur);
        const std::wstring base = std::wstring{ L"/repos/" } + kRepo + L"/releases";
        std::wstring err;
        try
        {
            if (allowPrerelease || allowNightly)
            {
                const std::string raw = HttpsGet(kApiHost, base + L"?per_page=30", timeoutMs, err);
                if (raw.empty())
                {
                    info.error = err.empty() ? std::wstring{ L"no response" } : err;
                    return info;
                }
                const auto parsed = json::Parse(detail::Utf8ToWide(raw));
                if (!parsed || parsed->type != json::Value::Type::Arr)
                {
                    info.error = L"unexpected response";
                    return info;
                }
                info.checked = true;
                for (const auto& rel : parsed->arr)
                {
                    if (rel.BoolAt(L"draft", false))
                    {
                        continue;
                    }
                    if (!ReleaseAllowedOnChannel(rel.StrAt(L"tag_name"), rel.BoolAt(L"prerelease", false), allowPrerelease, allowNightly))
                    {
                        continue; // off-channel (e.g. a nightly without the nightly opt-in) — keep scanning
                    }
                    ParseReleaseObj(rel, cur, info);
                    break; // first eligible non-draft is the newest release on this channel
                }
                if (info.latestTag.empty())
                {
                    info.error = L"no releases";
                }
            }
            else
            {
                const std::string raw = HttpsGet(kApiHost, base + L"/latest", timeoutMs, err);
                if (raw.empty())
                {
                    info.error = err.empty() ? std::wstring{ L"no response" } : err;
                    return info;
                }
                const auto parsed = json::Parse(detail::Utf8ToWide(raw));
                if (!parsed || parsed->type != json::Value::Type::Obj)
                {
                    info.error = L"unexpected response";
                    return info;
                }
                info.checked = true;
                if (parsed->Find(L"tag_name"))
                {
                    ParseReleaseObj(*parsed, cur, info);
                    if (info.isNightly)
                    {
                        // Belt: a nightly should NEVER surface from /releases/latest (it's published
                        // as a prerelease, which /latest excludes) — but a mis-published one must not
                        // reach the stable channel. Reads as up-to-date; the trail shows the tag.
                        info.available = false;
                        info.installable = false;
                        info.portableInstallable = false;
                    }
                }
                else
                {
                    info.error = L"no releases"; // {"message":"Not Found"} when the repo has no published release
                }
            }
        }
        catch (...)
        {
            info.error = L"check failed";
        }
        return info;
    }

    // ============================ persisted prefs (settings.json) ============================

    struct UpdatePrefs
    {
        bool allowPrerelease{ false };
        bool allowNightly{ false }; // NIGHTLY opt-in (warning-gated in the cog) — without it a nightly-tagged release is always skipped
        std::wstring skippedVersion; // a tag the user chose to skip (e.g. "v0.4.3")
        long long postponedUntilUnixMs{ 0 };
    };

    inline std::wstring SettingsPath(const std::wstring& stateDir)
    {
        return stateDir + L"\\settings.json";
    }

    // settings.json is the engine's ENVELOPE — `{version: 1, settings: {...}}` (Persistence.cpp
    // SerializeAppSettings) — so the update keys live NESTED under "settings". Reading/writing the
    // ROOT was the original bug: ReadPrefs never saw the cog-saved allowUpdatePrerelease (the
    // startup/hourly checks ran stable-only forever), and a Skip/Postpone written at the top level
    // was silently WIPED by the next engine save (which rebuilds the whole envelope from the
    // AppSettings struct). Nested-first with a top-level fallback: a file last touched by the
    // pre-fix RMW (strays beside "settings") or a hand-made flat file still honors the old choice.
    inline UpdatePrefs ReadPrefs(const std::wstring& stateDir)
    {
        UpdatePrefs p;
        try
        {
            const auto parsed = json::Parse(detail::ReadFileWide(SettingsPath(stateDir)));
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return p;
            }
            const json::Value* nested = parsed->Find(L"settings");
            const bool haveNested = nested && nested->type == json::Value::Type::Obj;
            const json::Value& o = haveNested ? *nested : *parsed;
            p.allowPrerelease = o.BoolAt(L"allowUpdatePrerelease", false);
            // Nightly postdates the envelope fix, so it has NO pre-fix top-level stray era — the
            // nested-or-flat read through `o` is the whole story (no legacy fallback below).
            p.allowNightly = o.BoolAt(L"allowUpdateNightly", false);
            p.skippedVersion = o.StrAt(L"updateSkippedVersion");
            p.postponedUntilUnixMs = o.I64At(L"updatePostponedUntilUnixMs", 0);
            if (haveNested)
            {
                // Legacy strays from the pre-fix top-level RMW: honor them only where the nested key is
                // unset, so an old Skip/Postpone isn't forgotten by the fix itself (the next
                // WriteUpdateState heals them into the envelope and drops the strays).
                if (!p.allowPrerelease)
                {
                    p.allowPrerelease = parsed->BoolAt(L"allowUpdatePrerelease", false);
                }
                if (p.skippedVersion.empty())
                {
                    p.skippedVersion = parsed->StrAt(L"updateSkippedVersion");
                }
                if (p.postponedUntilUnixMs == 0)
                {
                    p.postponedUntilUnixMs = parsed->I64At(L"updatePostponedUntilUnixMs", 0);
                }
            }
        }
        catch (...)
        {
            p = UpdatePrefs{}; // unreadable prefs read as pristine defaults — check stable, prompt normally
            try
            {
                LogUpdate(stateDir, L"prefs read CRASHED (exception \x2014 defaults assumed: stable channel, nothing skipped/postponed)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
        return p;
    }

    // Set-or-replace a member on an object (Json.h's Value::Set always APPENDS — for an RMW we must
    // replace an existing key, not duplicate it).
    inline void SetMember(json::Value& obj, const std::wstring& key, json::Value v)
    {
        for (auto& m : obj.members)
        {
            if (m.first == key)
            {
                m.second = std::move(v);
                return;
            }
        }
        obj.members.emplace_back(key, std::move(v));
    }

    // Mutable member lookup + removal (Json.h's Find is const-only and Set appends).
    inline json::Value* FindMember(json::Value& obj, std::wstring_view key)
    {
        for (auto& m : obj.members)
        {
            if (m.first == key)
            {
                return &m.second;
            }
        }
        return nullptr;
    }

    inline void RemoveMember(json::Value& obj, std::wstring_view key)
    {
        for (auto it = obj.members.begin(); it != obj.members.end();)
        {
            it = (it->first == key) ? obj.members.erase(it) : std::next(it);
        }
    }

    // Freshest-disk read-modify-write of settings.json: parse the whole file, set just the given
    // update key(s) INSIDE the engine's `{version, settings:{...}}` envelope (where AppSettings
    // round-trips them, so an engine save preserves instead of wiping them), re-serialize with
    // every other key preserved verbatim, and write ATOMICALLY. The EXE uses this to persist a
    // Skip/Postpone choice without linking the engine; the cog's Save preserves these same keys
    // from disk so a form Save never regresses them. A non-empty file that doesn't parse is NOT
    // ours to rebuild — bail (the choice stays unpersisted) rather than clobber the user's whole
    // settings with an update-keys-only skeleton; the engine's writes are atomic, so that is a
    // foreign/corrupt file, never a torn mid-write read. A file that EXISTS but cannot be read (a lock) is refused the
    // same way (PERSISTENCE.md §17): read as "", it used to be rebuilt as that skeleton — every other setting lost.
    inline bool WriteUpdateState(const std::wstring& stateDir, const std::wstring* skipTag, const long long* postponeMs)
    {
        try
        {
            bool unreadable = false;
            const std::wstring raw = detail::ReadFileWideForUpdate(SettingsPath(stateDir), unreadable);
            if (unreadable)
            {
                LogUpdate(stateDir, L"settings-write REFUSED (settings.json exists but could not be read \x2014 choice not persisted; the file keeps every setting)");
                return false;
            }
            const auto parsed = json::Parse(raw);
            const bool haveObj = parsed && parsed->type == json::Value::Type::Obj;
            if (!raw.empty() && !haveObj)
            {
                LogUpdate(stateDir, L"settings-write REFUSED (settings.json unparseable \x2014 choice not persisted)");
                return false;
            }
            json::Value root = haveObj ? *parsed : json::Value::MkObj();
            // Capture the pre-fix top-level strays for MIGRATION (not deletion): a legacy Skip/
            // Postpone/prerelease written beside "settings" by the old RMW is folded INTO the
            // envelope below when this write isn't itself setting that key and the nested key is
            // still unset — healing must never forget a choice the user already made. Root-level
            // structure is mutated FIRST (every root append/erase can reallocate `members`), the
            // nested `settings` pointer is taken LAST, and root is never touched after.
            const std::wstring straySkip = root.StrAt(L"updateSkippedVersion");
            const long long strayPostpone = root.I64At(L"updatePostponedUntilUnixMs", 0);
            const bool strayPrerelease = root.BoolAt(L"allowUpdatePrerelease", false);
            RemoveMember(root, L"updateSkippedVersion");
            RemoveMember(root, L"updatePostponedUntilUnixMs");
            RemoveMember(root, L"allowUpdatePrerelease");
            if (!FindMember(root, L"version"))
            {
                SetMember(root, L"version", json::Value::MkNum(1));
            }
            json::Value* settings = FindMember(root, L"settings");
            if (settings && settings->type != json::Value::Type::Obj)
            {
                *settings = json::Value::MkObj(); // a malformed "settings" — replace in place
            }
            else if (!settings)
            {
                SetMember(root, L"settings", json::Value::MkObj());
                settings = FindMember(root, L"settings");
            }
            if (skipTag)
            {
                SetMember(*settings, L"updateSkippedVersion", json::Value::MkStr(*skipTag));
            }
            else if (!straySkip.empty() && settings->StrAt(L"updateSkippedVersion").empty())
            {
                SetMember(*settings, L"updateSkippedVersion", json::Value::MkStr(straySkip));
            }
            if (postponeMs)
            {
                SetMember(*settings, L"updatePostponedUntilUnixMs", json::Value::MkNum(static_cast<double>(*postponeMs)));
            }
            else if (strayPostpone != 0 && settings->I64At(L"updatePostponedUntilUnixMs", 0) == 0)
            {
                SetMember(*settings, L"updatePostponedUntilUnixMs", json::Value::MkNum(static_cast<double>(strayPostpone)));
            }
            if (strayPrerelease && !settings->BoolAt(L"allowUpdatePrerelease", false))
            {
                SetMember(*settings, L"allowUpdatePrerelease", json::Value::MkBool(true));
            }
            std::filesystem::create_directories(std::filesystem::path{ stateDir });
            const bool ok = detail::WriteFileUtf8(SettingsPath(stateDir), json::Dump(root));
            if (!ok)
            {
                LogUpdate(stateDir, L"settings-write FAILED (skip/postpone not persisted)");
            }
            return ok;
        }
        catch (...)
        {
            // Best-effort trace, then swallow: a failed persist means the user gets re-asked, never
            // a crash. (LogUpdate itself never throws, but its ARGUMENT construction can — nest.)
            try
            {
                LogUpdate(stateDir, L"settings-write CRASHED (exception \x2014 choice not persisted)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    // Both return whether the choice actually PERSISTED (the RMW can refuse/fail) so ApplyDecision
    // can log an honest outcome — a swallowed failure here used to read as a successful postpone.
    inline bool WriteSkip(const std::wstring& stateDir, const std::wstring& tag)
    {
        return WriteUpdateState(stateDir, &tag, nullptr);
    }

    inline bool WritePostpone(const std::wstring& stateDir, long long untilUnixMs)
    {
        return WriteUpdateState(stateDir, nullptr, &untilUnixMs);
    }

    // ==================== "Remind me next restart" (declined this run) ====================

    // "Remind me next restart" means "leave me alone until the NEXT LAUNCH" — a decline silences the
    // startup + hourly checks ENTIRELY (gated BEFORE the network round-trip in RunUpdateCheckAndPrompt: no
    // query, no prompt — even a NEWER release published mid-run waits for the next launch; the
    // cog's explicit "Check for updates" stays fully live, it's user-initiated). The latch is
    // PROCESS-scoped and deliberately an ENVIRONMENT VARIABLE: Updater.h is compiled into BOTH
    // the app exe (the startup + hourly checks) and TerminalApp.dll (the cog's prompt) — an
    // inline/static would exist once PER MODULE, but the env block is one per PROCESS, so a decline
    // taken on the cog's prompt also silences the EXE's hourly timer. It dies with the
    // process; child processes inherit it (harmless — RunStartupUpdateCheck CLEARS it at every
    // fresh launch, so an installer-relaunched / child-spawned instance still asks). The tag is
    // stored for the log trail; the gate is PRESENCE-based.
    inline constexpr const wchar_t* kDeclinedEnvVar = L"AGENTMASTER_UPDATE_DECLINED";

    inline void MarkDeclinedThisRun(const std::wstring& tag) noexcept
    {
        ::SetEnvironmentVariableW(kDeclinedEnvVar, tag.empty() ? nullptr : tag.c_str());
    }

    // The declined tag ("" when nothing was declined this run). No-throw (GetEnv allocates): an
    // unreadable latch reads as "not declined" — fails toward ONE extra prompt, never toward a
    // silently dead updater.
    inline std::wstring DeclinedThisRunTag()
    {
        try
        {
            return detail::GetEnv(kDeclinedEnvVar);
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"declined-latch read CRASHED (exception \x2014 assuming not declined)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return {};
        }
    }

    // Exact-tag query (kept for tests + callers that reason about a specific version).
    inline bool WasDeclinedThisRun(const std::wstring& tag)
    {
        return !tag.empty() && DeclinedThisRunTag() == tag;
    }

    // ==================== started again after an update that did not complete ====================

    // The one-shot marker am-update.ps1 (Restart-PreviousApp) writes into the profile right before it starts
    // the INSTALLED version again after an update it did not finish — cancelled, approval declined or refused,
    // or failed: two lines, the release tag and the UTC write time in Unix milliseconds. The app it starts
    // reads and deletes it at once (RunStartupUpdateCheck), and that run then behaves as "Remind me next
    // restart". An app older than the marker ignores it; a newer one deletes a stale one.
    inline constexpr const wchar_t* kRestartedMarkerLeaf = L"am-update-restarted.txt";
    // How old a marker may be and still count: the script writes it a moment before it starts the app; an
    // older one is left over from a run whose start failed, and must not silence a later, unrelated launch.
    inline constexpr long long kRestartedMarkerFreshMs = 10LL * 60 * 1000;

    // Read and DELETE the restarted-after-update marker in stateDir.
    //   stateDir — the profile folder (the updater's state dir).
    //   nowMs    — the current UTC time in Unix milliseconds (a parameter, so a test controls the clock).
    //   returns  — the release tag when the marker exists, parses, and is fresh (written within
    //              kRestartedMarkerFreshMs, and not in the future by more than a minute); "" otherwise. Any
    //              marker found is deleted, fresh or not, so it acts at most once.
    //   throws   — std::bad_alloc only.
    inline std::wstring ConsumeRestartedAfterUpdateMarker(const std::wstring& stateDir, long long nowMs)
    {
        if (stateDir.empty())
        {
            return {};
        }
        const std::wstring path = stateDir + L"\\" + kRestartedMarkerLeaf;
        if (::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            return {};
        }
        const std::wstring text = Profiles::detail::ReadUtf8File(path);
        ::DeleteFileW(path.c_str()); // one-shot, whatever it held
        // Line 1: the tag; line 2: the write time. Trailing spaces / CRs are dropped from each.
        std::wstring tag, when;
        {
            size_t pos = 0;
            int line = 0;
            while (pos <= text.size() && line < 2)
            {
                size_t nl = text.find(L'\n', pos);
                if (nl == std::wstring::npos)
                {
                    nl = text.size();
                }
                std::wstring value = text.substr(pos, nl - pos);
                while (!value.empty() && (value.back() == L'\r' || value.back() == L' ' || value.back() == L'\t'))
                {
                    value.pop_back();
                }
                (line == 0 ? tag : when) = value;
                ++line;
                pos = nl + 1;
            }
        }
        if (tag.empty() || when.empty() || when.size() > 18 || !std::all_of(when.begin(), when.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        {
            return {};
        }
        const long long writtenMs = std::stoll(when); // ≤ 18 digits: always in range
        if (writtenMs > nowMs + 60LL * 1000 || nowMs - writtenMs > kRestartedMarkerFreshMs)
        {
            return {};
        }
        return tag;
    }

    // ==================== quiet after a restart (the running stamp) ====================
    //
    // The owner's rule of 2026-11-16: a launch that comes within a couple of minutes of the last run — a restart, a
    // close and reopen, a swap, the relaunch after a crash or a UI stall — must not offer an update. A launch offers one
    // only when at least 20 minutes passed since Agentmaster last ran on this profile: since it CLOSED, or, when it never
    // closed (a crash, a kill, a swap's stop), since it was last SEEN RUNNING. So the running app keeps a stamp in the
    // profile (RunningStampKeeper: written at launch, rewritten every minute, marked closed at a normal close) and the
    // startup check reads the previous run's stamp before it does anything else (RunStartupUpdateCheck). Only the launch
    // is quiet: the hourly check and the cog's "Check for updates" behave as before. UPDATER.md "Quiet after a restart".

    /// <summary>
    /// The profile file that says when Agentmaster last ran on this profile, read by the next launch's startup check.
    /// </summary>
    /// <remarks>
    /// Not a state document (PERSISTENCE.md §17): it holds no user data, so it is written in place, has no shadow and is
    /// left out of the version-change snapshots. A missing, torn or foreign copy reads as "no earlier run known", and the
    /// startup check then asks exactly as it did before this rule existed — the rule can only ever fail toward one extra
    /// prompt, never toward an updater that stays silent. Distinct from last-run.json (StateBackups.h: WHICH build ran last).
    /// </remarks>
    inline constexpr const wchar_t* kRunningStampLeaf = L"last-seen-running.json";

    /// <summary>
    /// How long after Agentmaster last ran a launch stays quiet: the startup check offers no update to a launch within it,
    /// and the hourly check (an hour after that launch) is the next one that can.
    /// </summary>
    /// <remarks>
    /// The owner's number ("at least 20 minutes"). Measured from the previous run's LAST stamp, so a run that crashed is
    /// judged by its last minute alive, at most kRunningStampPeriodMs before it died.
    /// </remarks>
    inline constexpr long long kQuietAfterLastRunMs = 20LL * 60 * 1000;

    /// <summary>
    /// How often the running app rewrites its stamp: the most by which "the last time it ran" can trail a crash or a kill.
    /// </summary>
    /// <remarks>A minute against a 20-minute rule: one small in-place write a minute, on a thread-pool thread.</remarks>
    inline constexpr DWORD kRunningStampPeriodMs = 60u * 1000u;

    /// <summary>
    /// How much later than its due time Windows may run a stamp tick, so it can batch the wake-up with other timers' (the
    /// thread-pool timer's window length): a few seconds of slack is nothing against the 20-minute rule.
    /// </summary>
    inline constexpr DWORD kRunningStampTickSlackMs = 5u * 1000u;

    /// <summary>
    /// The largest Unix-millisecond value a stamp may carry (the year 33658): a bigger one is foreign or corrupt, and is
    /// refused before it is cast to an integer (an out-of-range double-to-integer cast is undefined behavior).
    /// </summary>
    inline constexpr double kRunningStampMaxUnixMs = 1e15;

    /// <summary>What the running stamp says about one run of Agentmaster on this profile.</summary>
    struct RunningStamp
    {
        /// <summary>
        /// The last time the run was seen running, in Unix milliseconds (UTC): its close, or its last minute's stamp when it
        /// never closed. 0 = no stamp (no earlier run known): the startup check then asks as usual.
        /// </summary>
        long long seenRunningUnixMs{ 0 };

        /// <summary>When the run started, in Unix milliseconds (UTC); 0 when unknown. Only the log line uses it (the run's length).</summary>
        long long startedUnixMs{ 0 };

        /// <summary>
        /// Whether the run closed normally (its message loop ended, or Windows ended the session). False when it ended any
        /// other way: a crash, a kill, a swap's stop, the exit for an update — or when it is still running.
        /// </summary>
        bool closed{ false };

        /// <summary>The run's process id (0 when unknown). Only the log line uses it, to name the run.</summary>
        unsigned long pid{ 0 };
    };

    /// <summary>Reads the running stamp of a profile.</summary>
    /// <param name="stateDir">The profile folder.</param>
    /// <returns>
    /// The stamp; all zeros ("no earlier run known") when the folder is empty, or the file is missing, unreadable, not a JSON
    /// object, or carries no positive, sane last-seen time.
    /// </returns>
    /// <remarks>
    /// Never throws: an allocation failure is logged and reads as "no stamp" (the startup check then asks as before). The
    /// file is read whole and small; a missing file is the normal first run and logs nothing.
    /// </remarks>
    inline RunningStamp ReadRunningStamp(const std::wstring& stateDir) noexcept
    {
        try
        {
            if (stateDir.empty())
            {
                return {};
            }
            const auto parsed = json::Parse(detail::ReadFileWide(stateDir + L"\\" + kRunningStampLeaf));
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return {};
            }
            // Range-check every number as a double BEFORE the cast to an integer: a hand-edited or foreign file with 1e30
            // in it must read as "no stamp", never as an undefined cast's garbage.
            const auto sane = [](double ms) { return ms > 0 && ms < kRunningStampMaxUnixMs; };
            const double seen = parsed->NumAt(L"seenRunningUnixMs", 0);
            if (!sane(seen))
            {
                return {};
            }
            RunningStamp stamp;
            stamp.seenRunningUnixMs = static_cast<long long>(seen);
            const double started = parsed->NumAt(L"startedUnixMs", 0);
            stamp.startedUnixMs = sane(started) ? static_cast<long long>(started) : 0;
            stamp.closed = parsed->BoolAt(L"closed", false);
            const double pid = parsed->NumAt(L"pid", 0);
            stamp.pid = pid > 0 && pid <= 4294967295.0 ? static_cast<unsigned long>(pid) : 0;
            return stamp;
        }
        catch (...)
        {
            // Only bad_alloc reaches here (ReadFileWide logs its own failures, json::Parse throws bad_alloc only).
            try
            {
                LogUpdate(stateDir, L"running stamp: read CRASHED (exception \x2014 no earlier run assumed: the startup check runs as usual)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return {};
        }
    }

    /// <summary>Writes a running stamp into a profile, replacing the one there.</summary>
    /// <param name="stateDir">The profile folder (the profile bootstrap made it).</param>
    /// <param name="stamp">The stamp to write.</param>
    /// <returns>
    /// ERROR_SUCCESS when the whole stamp was written; otherwise the Win32 error that stopped it (ERROR_INVALID_PARAMETER
    /// for an empty folder, ERROR_NOT_ENOUGH_MEMORY when the text could not be built, ERROR_WRITE_FAULT for a short write).
    /// </returns>
    /// <remarks>
    /// Never throws and never logs: the heartbeat calls it every minute, so the CALLER logs a failure once per streak
    /// (RunningStampKeeper). Written IN PLACE, not through a temp file and a rename: a kill in the middle of a write can
    /// at worst leave a torn file, which reads as "no stamp" (one extra prompt at most), whereas a temp file such a kill
    /// left behind would stay in the profile for good. No flush either: the stamp need not survive a power cut.
    /// </remarks>
    inline DWORD WriteRunningStamp(const std::wstring& stateDir, const RunningStamp& stamp) noexcept
    {
        try
        {
            if (stateDir.empty())
            {
                return ERROR_INVALID_PARAMETER;
            }
            auto doc = json::Value::MkObj();
            doc.Set(L"seenRunningUnixMs", json::Value::MkNum(static_cast<double>(stamp.seenRunningUnixMs)));
            doc.Set(L"startedUnixMs", json::Value::MkNum(static_cast<double>(stamp.startedUnixMs)));
            doc.Set(L"closed", json::Value::MkBool(stamp.closed));
            doc.Set(L"pid", json::Value::MkNum(static_cast<double>(stamp.pid)));
            doc.Set(L"note", json::Value::MkStr(L"When Agentmaster last ran on this profile (rewritten every minute while it runs; closed = it closed normally). "
                                                L"A launch within 20 minutes of seenRunningUnixMs offers no update (UPDATER.md \"Quiet after a restart\")."));
            const std::string bytes = detail::WideToUtf8(json::Dump(doc));
            const std::wstring path = stateDir + L"\\" + kRunningStampLeaf;
            // Readers may share it (a starting copy of another install on the same profile); FILE_SHARE_DELETE so this
            // handle never blocks a profile cleanup or a rename.
            const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
            {
                return ::GetLastError();
            }
            DWORD wrote = 0;
            const BOOL ok = ::WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
            const DWORD writeError = ok ? ERROR_SUCCESS : ::GetLastError(); // read before CloseHandle can change it
            ::CloseHandle(file);
            if (!ok)
            {
                return writeError == ERROR_SUCCESS ? ERROR_WRITE_FAULT : writeError;
            }
            return wrote == bytes.size() ? ERROR_SUCCESS : ERROR_WRITE_FAULT;
        }
        catch (...)
        {
            // Only bad_alloc (building the text) reaches here. Not silent: the failure is the return value, which the
            // caller logs once per streak (a log line per failed minute would flood hooks.log).
            return ERROR_NOT_ENOUGH_MEMORY;
        }
    }

    /// <summary>
    /// Whether a launch at <paramref name="nowMs"/> comes within <paramref name="quietMs"/> of the last time Agentmaster
    /// was seen running on this profile — a restart, which offers no update.
    /// </summary>
    /// <param name="nowMs">The launch time, in Unix milliseconds (UTC); 0 or less is no time and never quiet.</param>
    /// <param name="lastSeenRunningMs">The previous run's RunningStamp::seenRunningUnixMs; 0 or less = no earlier run known.</param>
    /// <param name="quietMs">The quiet window (kQuietAfterLastRunMs); 0 or less turns the rule off.</param>
    /// <returns>
    /// True when the two times are less than the window apart, on either side: a stamp a few minutes AHEAD of now (the
    /// clock was set back since that run) still counts as "just ran", while one further ahead than the window proves
    /// nothing about the last run and does not count — so a wrong clock can quiet one launch, never the updater for good.
    /// </returns>
    /// <remarks>Pure; the harness pins its edges (TestUpdaterVersionLogic).</remarks>
    inline bool IsWithinQuietAfterLastRun(long long nowMs, long long lastSeenRunningMs, long long quietMs) noexcept
    {
        if (nowMs <= 0 || lastSeenRunningMs <= 0 || quietMs <= 0)
        {
            return false;
        }
        // Both are positive, so the difference cannot overflow.
        const long long since = nowMs - lastSeenRunningMs;
        return since < quietMs && since > -quietMs;
    }

    /// <summary>A short span for the quiet gate's log line: seconds under a minute ("42s"), else FormatSpanShort's ("3m", "1h5m").</summary>
    /// <param name="ms">The span in milliseconds; a negative span reads as 0s.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring FormatAgoShort(long long ms)
    {
        if (ms < 60LL * 1000)
        {
            return std::to_wstring(ms < 0 ? 0 : ms / 1000) + L"s";
        }
        return FormatSpanShort(ms);
    }

    /// <summary>
    /// How the previous run on this profile ended, in the words of the [update] trail: "the previous run (pid N) closed 42s
    /// ago, after running 3h12m", "... was last seen running 3m ago and ended without closing (a crash, a kill, a swap or
    /// an update) ...", or that no earlier run is recorded. The line that tells a crash, a kill or a swap's stop from a
    /// normal close at the next launch (2026-12-03: it was the first clue that production's "crash" was a swap).
    /// </summary>
    /// <param name="lastRun">The previous run's stamp, read before this run wrote its own (RunningStampKeeper::BeginRun).</param>
    /// <param name="nowMs">The launch time, in Unix milliseconds (UTC).</param>
    /// <returns>The description; never empty.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    /// <remarks>
    /// Pure apart from allocation; the harness pins it. QuietAfterLastRunVerdict words its "skipped" line with it, and the
    /// startup line of an install off the updater's channel that still keeps a stamp (a layout folder) uses it alone.
    /// </remarks>
    inline std::wstring DescribeLastRun(const RunningStamp& lastRun, long long nowMs)
    {
        if (lastRun.seenRunningUnixMs <= 0)
        {
            return L"no earlier run is recorded on this profile";
        }
        const long long since = nowMs - lastRun.seenRunningUnixMs;
        std::wstring who = L"the previous run";
        if (lastRun.pid != 0)
        {
            who += L" (pid " + std::to_wstring(lastRun.pid) + L")";
        }
        std::wstring what;
        if (since < 0)
        {
            what = who + L" was last seen running " + FormatAgoShort(-since) + L" AHEAD of this clock (the clock was set back since)";
        }
        else if (lastRun.closed)
        {
            what = who + L" closed " + FormatAgoShort(since) + L" ago";
        }
        else
        {
            what = who + L" was last seen running " + FormatAgoShort(since) + L" ago and ended without closing (a crash, a kill, a swap or an update)";
        }
        // The run's length only when a stamp came after its launch stamp (a minute's tick, or its close): a run killed within
        // its first minute left only the launch stamp, and "after running 0s" would be a guess dressed as a fact.
        if (lastRun.startedUnixMs > 0 && lastRun.startedUnixMs < lastRun.seenRunningUnixMs)
        {
            what += L", after running " + FormatAgoShort(lastRun.seenRunningUnixMs - lastRun.startedUnixMs);
        }
        return what;
    }

    /// <summary>
    /// The startup check's verdict on a launch: the words of its "skipped" log line when the launch comes within the quiet
    /// window of the previous run, or "" when the launch may offer an update.
    /// </summary>
    /// <param name="lastRun">The previous run's stamp, read before this run wrote its own (RunningStampKeeper::BeginRun).</param>
    /// <param name="nowMs">The launch time, in Unix milliseconds (UTC).</param>
    /// <param name="quietMs">The quiet window (kQuietAfterLastRunMs).</param>
    /// <returns>
    /// "" when no earlier run is known or it is at least <paramref name="quietMs"/> away; otherwise the reason, naming the
    /// previous run, how it ended, how long ago (DescribeLastRun), and that the hourly check asks later.
    /// </returns>
    /// <exception cref="std::bad_alloc">The text could not be built (RunStartupUpdateCheck catches it and asks as usual).</exception>
    /// <remarks>Pure apart from allocation; the harness pins it.</remarks>
    inline std::wstring QuietAfterLastRunVerdict(const RunningStamp& lastRun, long long nowMs, long long quietMs = kQuietAfterLastRunMs)
    {
        if (!IsWithinQuietAfterLastRun(nowMs, lastRun.seenRunningUnixMs, quietMs))
        {
            return {};
        }
        return DescribeLastRun(lastRun, nowMs) + L" \x2014 a launch within " + FormatSpanShort(quietMs) +
               L" of the last run offers no update (the hourly check asks later; the cog's check stays live)";
    }

    /// <summary>
    /// Keeps this process's running stamp: BeginRun reads the previous run's stamp and writes this run's first one,
    /// StartHeartbeat rewrites it every minute from a thread-pool timer, EndRun stops the timer and marks the run closed.
    /// </summary>
    /// <remarks>
    /// <para>One per process, in the EXE (WindowEmperor.cpp's g_amRunningStamp), and only where KeepsRunningStamp() says so:
    /// the updater's channel (whose startup check reads it for "quiet after a restart") and a release package registered
    /// from a layout folder (off the channel, but its startup line still says how the previous run ended: DescribeLastRun).
    /// The ticks run on a thread-pool thread, never the UI thread — all windows share that one thread, and a file write on a
    /// slow or scanned disk would stall every window.</para>
    /// <para>The process normally ends in TerminateProcess, so the destructor rarely runs; when it does (the harness) it
    /// stops the timer and waits for a running tick, so no callback can run into freed memory. Neither copyable nor
    /// movable: the timer's callback holds this object's address.</para>
    /// </remarks>
    class RunningStampKeeper
    {
    public:
        /// <summary>Makes an idle keeper: nothing is read or written until BeginRun.</summary>
        RunningStampKeeper() = default;

        RunningStampKeeper(const RunningStampKeeper&) = delete;
        RunningStampKeeper& operator=(const RunningStampKeeper&) = delete;
        RunningStampKeeper(RunningStampKeeper&&) = delete;
        RunningStampKeeper& operator=(RunningStampKeeper&&) = delete;

        /// <summary>Stops the heartbeat (waiting for a running tick) without marking the run closed.</summary>
        /// <remarks>Only a keeper that goes out of scope gets here (the harness); the app ends in TerminateProcess first.</remarks>
        ~RunningStampKeeper()
        {
            _StopTimer();
        }

        /// <summary>
        /// Starts this run's stamp: reads the stamp the previous run left, then writes this run's first one (started and seen
        /// now, not closed). Call it once, at launch, BEFORE the startup check — the startup check judges the launch by the
        /// stamp this returns, and the file holds this run's stamp from here on.
        /// </summary>
        /// <param name="stateDir">The profile folder.</param>
        /// <param name="nowMs">The launch time, in Unix milliseconds (UTC); a parameter so the harness controls the clock.</param>
        /// <returns>
        /// The previous run's stamp (all zeros when none is known). A second call writes nothing and returns what the first
        /// call read, so a stray second call can never make this run judge itself as "the previous run".
        /// </returns>
        /// <remarks>Never throws; a failed write is logged once and leaves the previous run's stamp in place.</remarks>
        RunningStamp BeginRun(const std::wstring& stateDir, long long nowMs) noexcept
        {
            if (_begun)
            {
                return _previousRun;
            }
            try
            {
                _stateDir = stateDir;
            }
            catch (...)
            {
                // bad_alloc copying a path: this run keeps no stamp (the next launch asks as usual). Logged to the folder
                // given, which needs no copy.
                try
                {
                    LogUpdate(stateDir, L"running stamp: could not start (exception \x2014 this run keeps no stamp; the next launch asks as usual)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
                return {};
            }
            _previousRun = ReadRunningStamp(_stateDir);
            _startedUnixMs = nowMs;
            _pid = ::GetCurrentProcessId();
            _begun = true;
            _Write(nowMs, false);
            return _previousRun;
        }

        /// <summary>
        /// Keeps the stamp fresh: rewrites it every <paramref name="periodMs"/> from a thread-pool timer until EndRun, so a
        /// run that never closes (a crash, a kill, a swap) still leaves a "last seen running" at most one period old.
        /// </summary>
        /// <param name="periodMs">The period (kRunningStampPeriodMs; the harness passes a short one). 0 is refused.</param>
        /// <returns>True when the timer runs; false before BeginRun, after EndRun, when it already runs, or when Windows
        /// refused the timer (logged: this run then keeps only its launch stamp).</returns>
        /// <remarks>Never throws. Call it from the thread that will call EndRun (the EXE's main thread).</remarks>
        bool StartHeartbeat(DWORD periodMs = kRunningStampPeriodMs) noexcept
        {
            if (!_begun || _ended || _timer || periodMs == 0)
            {
                return false;
            }
            _timer = ::CreateThreadpoolTimer(&RunningStampKeeper::_OnTimer, this, nullptr);
            if (!_timer)
            {
                const DWORD error = ::GetLastError();
                try
                {
                    LogUpdate(_stateDir, L"running stamp: the minute heartbeat could not start (Win32 error " + std::to_wstring(error) +
                                             L") \x2014 this run keeps only its launch stamp, so a restart long after this launch may still be quiet");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
                return false;
            }
            // A NEGATIVE due time is relative, in 100 ns units: the first tick one period from now (BeginRun just wrote).
            LARGE_INTEGER relative{};
            relative.QuadPart = -static_cast<LONGLONG>(periodMs) * 10000LL;
            FILETIME due{};
            due.dwLowDateTime = relative.LowPart;
            due.dwHighDateTime = static_cast<DWORD>(relative.HighPart);
            ::SetThreadpoolTimer(_timer, &due, periodMs, kRunningStampTickSlackMs);
            return true;
        }

        /// <summary>
        /// Ends this run's stamp at a normal close: stops the heartbeat (waiting for a tick that is running), then writes the
        /// closing stamp (seen now, closed). Later calls do nothing.
        /// </summary>
        /// <param name="nowMs">The close time, in Unix milliseconds (UTC).</param>
        /// <remarks>
        /// Never throws. Call it from the thread that started the heartbeat, never from a tick (waiting for the ticks from
        /// inside one would wait for itself). The timer is stopped FIRST so a tick cannot land after the closing stamp and
        /// write "not closed" over it.
        /// </remarks>
        void EndRun(long long nowMs) noexcept
        {
            if (!_begun || _ended)
            {
                return;
            }
            _ended = true;
            _StopTimer();
            _Write(nowMs, true);
        }

        /// <summary>Whether BeginRun ran: this run keeps a stamp.</summary>
        /// <returns>True after BeginRun (even when its write failed).</returns>
        bool Begun() const noexcept
        {
            return _begun;
        }

    private:
        /// <summary>The thread-pool timer's tick: rewrites the stamp with the current time.</summary>
        /// <param name="instance">The callback instance (unused).</param>
        /// <param name="context">The keeper (StartHeartbeat passes `this`; it outlives the timer, see _StopTimer).</param>
        /// <param name="timer">The timer (unused).</param>
        static void CALLBACK _OnTimer(PTP_CALLBACK_INSTANCE instance, PVOID context, PTP_TIMER timer) noexcept
        {
            UNREFERENCED_PARAMETER(instance);
            UNREFERENCED_PARAMETER(timer);
            static_cast<RunningStampKeeper*>(context)->_Write(NowUnixMs(), false);
        }

        /// <summary>
        /// Writes the stamp (started at launch, seen <paramref name="nowMs"/>, closed as given), logging only the CHANGES of
        /// outcome: the first failure of a streak and the first success after one, so a profile that cannot be written logs
        /// two lines, not one a minute.
        /// </summary>
        /// <param name="nowMs">The time the run is seen running, in Unix milliseconds (UTC).</param>
        /// <param name="closed">Whether this is the closing stamp.</param>
        void _Write(long long nowMs, bool closed) noexcept
        {
            RunningStamp stamp;
            stamp.seenRunningUnixMs = nowMs;
            stamp.startedUnixMs = _startedUnixMs;
            stamp.closed = closed;
            stamp.pid = _pid;
            const DWORD error = WriteRunningStamp(_stateDir, stamp);
            const bool failed = error != ERROR_SUCCESS;
            // exchange: one tick at a time in practice, but a tick that outlasts a period may overlap the next one, and
            // EndRun writes from another thread (after the timer stopped): the flag decides which writer logs a change.
            if (_failing.exchange(failed) == failed)
            {
                return; // same outcome as the last write: nothing new to say
            }
            try
            {
                LogUpdate(_stateDir, failed ? L"running stamp: " + std::wstring{ kRunningStampLeaf } + L" could not be written (Win32 error " + std::to_wstring(error) +
                                                  L") \x2014 a launch soon after this run may still offer an update; retried every minute" :
                                              L"running stamp: written again");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }

        /// <summary>Stops the heartbeat for good: no more ticks, a queued one cancelled, a running one waited for.</summary>
        /// <remarks>Never call it from a tick (it would wait for itself). Safe when no timer runs.</remarks>
        void _StopTimer() noexcept
        {
            if (!_timer)
            {
                return;
            }
            ::SetThreadpoolTimer(_timer, nullptr, 0, 0); // no due time: no more ticks
            ::WaitForThreadpoolTimerCallbacks(_timer, TRUE); // TRUE: cancel a tick still queued, wait for a running one
            ::CloseThreadpoolTimer(_timer);
            _timer = nullptr;
        }

        /// <summary>The profile folder the stamp lives in (set by BeginRun, read by every tick: never changed after).</summary>
        std::wstring _stateDir;
        /// <summary>The previous run's stamp, as BeginRun read it (a second BeginRun returns it again).</summary>
        RunningStamp _previousRun;
        /// <summary>This run's launch time, in every stamp it writes.</summary>
        long long _startedUnixMs{ 0 };
        /// <summary>This process's id, in every stamp it writes.</summary>
        unsigned long _pid{ 0 };
        /// <summary>The heartbeat timer; null while none runs.</summary>
        PTP_TIMER _timer{ nullptr };
        /// <summary>Whether BeginRun ran (only the owner's thread reads or writes it).</summary>
        bool _begun{ false };
        /// <summary>Whether EndRun ran: the closing stamp is final (only the owner's thread reads or writes it).</summary>
        bool _ended{ false };
        /// <summary>Whether the last write failed: the log reports a change of outcome once, not every minute.</summary>
        std::atomic<bool> _failing{ false };
    };

    // ============================ the prompt ============================

    enum class Decision
    {
        // "Remind me next restart" — the default radio, and the Cancel / X / any-failure outcome.
        // Persists NOTHING: it latches the process-scoped declined-this-run marker, so the startup
        // + hourly checks are off until the next LAUNCH (which clears it). Named for what actually
        // happens, unlike the "Not now" BUTTON it replaces, whose wording promised nothing.
        RemindNextRestart,
        UpdateNow,
        PostponeTomorrow, // "Remind me tomorrow" — the next local 08:00 (NOT a rolling 24h)
        Postpone3,
        Postpone7,
        Postpone30,
        Skip
    };

    // What the prompt window answered: the TaskDialog's button and radio ids, so ShowUpdatePrompt maps one answer for both.
    struct PromptWindowAnswer
    {
        int button{ IDCANCEL }; // the pressed button's id; IDCANCEL for Esc, ✕, Alt+F4 or a quit
        int radio{ 0 }; // the selected radio's id
    };

    // The prompt window with the release notes (UpdaterPromptWindow.h, a part included at this file's end): shows `cfg`'s
    // words and choices beside the notes and answers with `cfg`'s ids; nothing when it could not be shown, and the caller
    // then shows the TaskDialog. Declared here because ShowUpdatePrompt calls it before its definition is reached.
    inline std::optional<PromptWindowAnswer> ShowUpdatePromptWindow(HWND owner, const UpdateInfo& info, const TASKDIALOGCONFIG& cfg) noexcept;

    // The "same question" shown at startup AND from the cog: TWO buttons (Update now / Postpone), with
    // the postpone DURATION chosen via a radio group (tomorrow 08:00 / 3 / 7 / 30 days / skip this version) — the
    // TaskDialog analog of the requested dropdown (a TaskDialog can't host a combobox; radios are
    // the idiomatic in-dialog choice). Cancel / X == the default radio, "Remind me next restart" — and
    // ALSO the answer on any exception: a broken prompt must never crash the caller (the cog path
    // calls this straight off a UI lambda) nor fabricate a consequential choice.
    // It is shown in the prompt WINDOW, the release notes beside these same words and choices (ShowUpdatePromptWindow);
    // the TaskDialog built here is that window's fallback, and both answer with the ids below.
    inline Decision ShowUpdatePrompt(HWND owner, const UpdateInfo& info)
    {
        // The allocating part (string building) under guard; the remainder is plain structs + one
        // Win32 call, which do not throw.
        std::wstring instruction, content, footer, tomorrowLabel{ L"Remind me tomorrow" };
        try
        {
            // The tomorrow radio names the instant it actually resolves to ("Remind me tomorrow
            // (Sat, 8:00 AM)"), because that instant is NOT "now + a day" — and in the small hours
            // it isn't even the next calendar day. The weekday + locale-formatted time remove both
            // ambiguities; a formatting failure silently keeps the plain label.
            SYSTEMTIME morning{};
            NextLocalMorningUnixMs(kPostponeMorningHour, &morning);
            if (morning.wYear != 0) // zeroed == the timezone-conversion fallback -> plain label
            {
                wchar_t day[64]{}, clock[64]{};
                if (::GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &morning, L"ddd", day, ARRAYSIZE(day), nullptr) > 0 &&
                    ::GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &morning, nullptr, clock, ARRAYSIZE(clock)) > 0)
                {
                    tomorrowLabel += L" (" + std::wstring{ day } + L", " + clock + L")";
                }
            }

            instruction = L"Agentmaster " + DisplayVersion(info) + L" is available";
            content = L"You're on v" + info.currentVersionStr + L".\n\n";
            if (info.isNightly)
            {
                // The nightly opt-in already warned once (the cog's confirm), but the prompt is where
                // the install decision happens — restate what a nightly IS right where it's chosen.
                content += L"\x26A0 This is a NIGHTLY build \x2014 an unstable development version. It may have memory leaks, CPU issues, and crashes.\n\n";
            }
            content += InstallableForThisInstall(info) ?
                           L"Choose \x201CUpdate now\x201D and Agentmaster will close and reopen automatically once the new version is installed, or pick when to be reminded." :
                           L"Choose \x201CUpdate now\x201D to open the download page, or pick when to be reminded.";
            if (IsPortableUpdateTarget() && Profiles::IsMachineCopy())
            {
                // An all-users install (or a folder this account cannot write): the update must replace
                // files only an administrator may change, so say so BEFORE the UAC prompt appears — and that
                // a user without an administrator at hand is not stuck (am-update.ps1 offers the per-user install).
                content += L"\n\nAgentmaster is installed for all users of this PC: updating it needs administrator approval (a Windows prompt appears). "
                           L"Without it, the update can install the new version just for you instead: no administrator rights, and your sessions and settings are kept.";
            }
            else if (!IsPortableUpdateTarget() && InstallableForThisInstall(info))
            {
                // The MSIX package: every release is signed with its own certificate, which must be
                // trusted machine-wide once per release — the one step of a package update that needs
                // administrator approval (am-update.ps1 offers the no-admin per-user install instead).
                content += L"\n\nA package update may ask for administrator approval once, to trust the new release's signing certificate.";
            }
            // "What's new" OPENS this release's GitHub page (the changelog fixated on the specific
            // release), rather than dumping notes inline — a TaskDialog hyperlink (TDF_ENABLE_HYPERLINKS)
            // that UpdatePromptCallback ShellExecutes on click. The URL has no chars that need escaping
            // inside the <a href="…"> markup (a GitHub release URL).
            footer = L"<a href=\"" + ChangelogUrl(info) + L"\">What's new \x2192</a>";
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"prompt build CRASHED (exception \x2014 treated as remind-next-restart, no dialog shown)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return Decision::RemindNextRestart;
        }

        constexpr int idUpdate = 2001, idPostpone = 2002;
        // Declared in DISPLAY order (the array below is what the user reads top-to-bottom); the ids
        // are dialog-local and never persisted, so they exist only to be matched back below.
        constexpr int ridRestart = 3000, ridTomorrow = 3001, rid3 = 3002, rid7 = 3003, rid30 = 3004, ridSkip = 3005;

        const TASKDIALOG_BUTTON buttons[] = {
            { idUpdate, L"Update now" },
            { idPostpone, L"Postpone" },
        };
        // "Remind me next restart" is FIRST + default: every other radio commits something durable
        // (a postpone instant, or a skipped tag), so the pre-selected one must be the choice that
        // writes nothing — the same outcome Cancel / X gives. It replaced the old "Not now" BUTTON:
        // as a button it was a third way to dismiss with no stated consequence, and it sat beside
        // "Postpone" implying it was NOT one, when it is exactly that — the shortest one.
        const TASKDIALOG_BUTTON radios[] = {
            { ridRestart, L"Remind me next restart" },
            { ridTomorrow, tomorrowLabel.c_str() },
            { rid3, L"Remind me in 3 days" },
            { rid7, L"Remind me in 7 days" },
            { rid30, L"Remind me in 30 days" },
            { ridSkip, L"Skip this version" },
        };

        TASKDIALOGCONFIG cfg{};
        cfg.cbSize = sizeof(cfg);
        cfg.hwndParent = owner;
        cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT | TDF_ENABLE_HYPERLINKS;
        cfg.pszWindowTitle = L"Agentmaster";
        cfg.pszMainIcon = TD_INFORMATION_ICON;
        cfg.pszMainInstruction = instruction.c_str();
        cfg.pszContent = content.c_str();
        cfg.cButtons = ARRAYSIZE(buttons);
        cfg.pButtons = buttons;
        cfg.nDefaultButton = idUpdate;
        cfg.cRadioButtons = ARRAYSIZE(radios);
        cfg.pRadioButtons = radios;
        cfg.nDefaultRadioButton = ridRestart;
        cfg.pszFooter = footer.c_str();
        cfg.pszFooterIcon = TD_INFORMATION_ICON;
        cfg.pfCallback = UpdatePromptCallback;

        int pressed = 0, radio = ridRestart;
        // The window with the release notes first (UPDATER.md "The prompt window"); the TaskDialog when it could not be shown (or
        // AGENTMASTER_UPDATE_PROMPT=taskdialog). Both are echoed to the command's console (DialogEcho.h): at a launch from a
        // shell this prompt holds the startup, and the caller reads which version is offered, every postpone option, and
        // the answer.
        if (const auto shown = ShowUpdatePromptWindow(owner, info, cfg))
        {
            pressed = shown->button;
            radio = shown->radio;
        }
        else if (FAILED(DialogEcho::ShowTaskDialogIndirect(&cfg, &pressed, &radio, nullptr)))
        {
            return Decision::RemindNextRestart; // comctl v6 unavailable / unexpected failure -> least-destructive
        }
        switch (pressed)
        {
        case idUpdate:
            return Decision::UpdateNow;
        case idPostpone:
            // Every arm is matched EXPLICITLY and the fall-through is the write-nothing choice: an
            // unknown/absent radio must land on the default's outcome, never on a durable one.
            return radio == ridTomorrow ? Decision::PostponeTomorrow :
                   radio == rid3 ? Decision::Postpone3 :
                   radio == rid7 ? Decision::Postpone7 :
                   radio == rid30 ? Decision::Postpone30 :
                   radio == ridSkip ? Decision::Skip :
                                      Decision::RemindNextRestart;
        default:
            return Decision::RemindNextRestart; // Cancel / X / Esc
        }
    }

    // ============================ the embedded installer ============================

    // The installer PowerShell — the REAL am-update.ps1 file (src/cascadia/TerminalApp/AgentMaster/),
    // compiled into the app exe as the AM_UPDATE_PS1 RT_RCDATA resource and read from the
    // binary here. It is NEVER fetched from GitHub, and never read/copied/opened as a loose file on
    // disk. It mirrors tools\Install-Agentmaster.ps1's install core + recovery (VCLibs dependency,
    // conflicting-install removal) and adds the in-app specifics (wait-for-app, relaunch, -Uninstall).
    // The dynamic values (bundle/cer URL, version, sha256, family, wait-pid) are passed as real
    // PARAMETERS by the generated .cmd — no string substitution into the script body.
    inline std::wstring InstallerPs1()
    {
        return detail::LoadResourceTextUtf8(L"AM_UPDATE_PS1");
    }

    // The first line of every generated .cmd launcher (am-update.cmd, am-uninstall.cmd,
    // am-uninstall-portable.cmd). They are written as UTF-8 without a BOM (WriteFileUtf8), and cmd.exe decodes
    // a batch file in the CONSOLE'S code page (437, 862, ... — the OEM one of a new console window), so a
    // non-ASCII path in a later line — a profile or install folder under a Windows user name with Hebrew
    // letters or an umlaut — reached PowerShell garbled and the update or uninstall failed on a folder that
    // "does not exist" (found in a code review on 2026-10-21). cmd reads a batch file again line by line, so
    // switching the console to UTF-8 (65001) first makes every later line decode right. ASCII on purpose:
    // it is read before the switch.
    inline constexpr const wchar_t* kCmdUtf8Prologue = L"@chcp 65001 >nul\r\n";

    // Quote a value for a generated .cmd line: wrap in double-quotes and double any % (cmd's escape
    // metacharacter). Our values (URLs / a version / a 64-hex digest / a PFN) never contain a quote.
    inline std::wstring CmdArg(std::wstring_view v)
    {
        std::wstring out;
        out.reserve(v.size() + 2);
        out.push_back(L'"');
        for (const wchar_t c : v)
        {
            if (c == L'%')
            {
                out += L"%%";
            }
            else
            {
                out.push_back(c);
            }
        }
        out.push_back(L'"');
        return out;
    }

    // Materialize am-update.ps1 (from the embedded resource) + a tiny am-update.cmd launcher into
    // stateDir and launch the .cmd DETACHED (it survives this process exiting). The .cmd invokes the
    // .ps1 with the resolved values as parameters. A PORTABLE target runs the script's -Portable
    // mode instead (zip download + in-place binary swap of <exedir>, preserving settings\ +
    // profile\ + profile.path, then relaunch). Rights are the SCRIPT's business: a portable folder
    // this account cannot write (the all-users install) gets only its file swap elevated (one UAC
    // prompt) while the relaunch stays unelevated, and a package update whose new certificate needs an
    // administrator can switch to the per-user install instead (-ZipUrl rides along for that); so can an
    // all-users copy whose approval is declined or refused (-ProfileDir, this app's profile, makes the
    // per-user copy use the same data). The script starts the INSTALLED version again after an update that
    // failed or was cancelled, so quitting for it never leaves the user without the app.
    // Returns true if launched — the caller MUST then exit / quit the app so the package/exe isn't in
    // use while it upgrades + relaunches.
    inline bool LaunchInstaller(const std::wstring& stateDir, const UpdateInfo& info)
    {
        try
        {
            const bool portable = IsPortableUpdateTarget();
            if (!InstallableForThisInstall(info))
            {
                return false;
            }
            // Belt on top of ParseReleaseObj's gate: never hand a non-own-repo URL to a script that
            // downloads + installs it, no matter how the UpdateInfo was assembled.
            if (portable ? !IsTrustedAssetUrl(info.zipUrl) :
                           (!IsTrustedAssetUrl(info.bundleUrl) || !IsTrustedAssetUrl(info.cerUrl)))
            {
                LogUpdate(stateDir, L"installer REFUSED (asset URL outside our release downloads)");
                return false;
            }
            std::wstring portableDir;
            if (portable)
            {
                portableDir = Profiles::detail::ExeDirPath();
                if (portableDir.empty())
                {
                    LogUpdate(stateDir, L"installer REFUSED (portable target but the exe dir is unresolvable)");
                    return false;
                }
            }
            const std::wstring ps1 = InstallerPs1();
            if (ps1.empty())
            {
                LogUpdate(stateDir, L"installer REFUSED (AM_UPDATE_PS1 resource missing \x2014 broken build)");
                return false; // the AM_UPDATE_PS1 resource is missing (only possible in a broken build)
            }

            std::wstring cmd = kCmdUtf8Prologue; // a non-ASCII path below must reach PowerShell intact
            cmd += L"@echo off\r\ntitle Agentmaster Update\r\n";
            cmd += L"powershell -NoProfile -ExecutionPolicy Bypass -File \"%~dp0am-update.ps1\"";
            if (portable)
            {
                cmd += L" -Portable";
                cmd += L" -PortableDir " + CmdArg(portableDir);
                cmd += L" -ZipUrl " + CmdArg(info.zipUrl);
                if (!info.zipSha256.empty())
                {
                    cmd += L" -ZipSha256 " + CmdArg(info.zipSha256);
                }
            }
            else
            {
                cmd += L" -BundleUrl " + CmdArg(info.bundleUrl);
                cmd += L" -CerUrl " + CmdArg(info.cerUrl);
                if (!info.bundleSha256.empty())
                {
                    cmd += L" -BundleSha256 " + CmdArg(info.bundleSha256);
                }
                cmd += L" -Family " + CmdArg(kReleaseFamily);
                // The release's portable zip rides along (when it has one for this arch): a package update
                // whose new signing certificate cannot be trusted (no administrator at hand) can then switch
                // to the per-user install — no administrator rights, the same data — instead of failing.
                if (!info.zipUrl.empty() && IsTrustedAssetUrl(info.zipUrl))
                {
                    cmd += L" -ZipUrl " + CmdArg(info.zipUrl);
                    if (!info.zipSha256.empty())
                    {
                        cmd += L" -ZipSha256 " + CmdArg(info.zipSha256);
                    }
                }
            }
            cmd += L" -Version " + CmdArg(DisplayVersion(info));
            cmd += L" -WaitPid " + std::to_wstring(::GetCurrentProcessId());
            // The profile this app runs on: a switch to the per-user install (from the package, or instead of
            // an all-users copy that cannot be updated) points the new copy at exactly this data. No trailing
            // backslash: inside quotes `\"` would escape the closing quote for PowerShell's command line.
            std::wstring profileArg = stateDir;
            while (!profileArg.empty() && (profileArg.back() == L'\\' || profileArg.back() == L'/'))
            {
                profileArg.pop_back();
            }
            if (!profileArg.empty())
            {
                cmd += L" -ProfileDir " + CmdArg(profileArg);
            }
            cmd += L"\r\n";

            const std::wstring ps1Path = stateDir + L"\\am-update.ps1";
            const std::wstring cmdPath = stateDir + L"\\am-update.cmd";
            try
            {
                std::filesystem::create_directories(std::filesystem::path{ stateDir });
            }
            catch (...)
            {
                // deliberately quiet: if the dir is truly unusable the very next WriteFileUtf8
                // fails AND logs ("file-write FAILED (temp open)"), so the failure is never silent
            }
            if (!detail::WriteFileUtf8(ps1Path, ps1) || !detail::WriteFileUtf8(cmdPath, cmd))
            {
                LogUpdate(stateDir, L"installer materialize FAILED (am-update.ps1 / am-update.cmd write)");
                return false;
            }
            const HINSTANCE h = ::ShellExecuteW(nullptr, L"open", cmdPath.c_str(), nullptr, stateDir.c_str(), SW_SHOWNORMAL);
            return reinterpret_cast<INT_PTR>(h) > 32;
        }
        catch (...)
        {
            // false == "not launched": the caller keeps the app open and the user can retry — the
            // one thing that must never happen is exiting the app with NO installer running.
            try
            {
                LogUpdate(stateDir, L"installer launch CRASHED (exception \x2014 not launched)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    // Materialize the SAME am-update.ps1 + an am-uninstall.cmd launcher that runs it with -Uninstall,
    // and launch it DETACHED. Removes THIS install's package (the current package family — release OR
    // dev), per-user, no admin; profile data (e.g. ~/.agentmaster) lives outside the package and is
    // kept. Returns true if launched (caller then quits so the package isn't in use); false if this
    // is an unpackaged build (nothing registered to remove) or the resource is missing.
    inline bool LaunchUninstaller(const std::wstring& stateDir)
    {
        try
        {
            const std::wstring family = Profiles::PackageFamilyName();
            if (family.empty())
            {
                return false; // unpackaged — there is no registered package to uninstall
            }
            const std::wstring ps1 = InstallerPs1();
            if (ps1.empty())
            {
                LogUpdate(stateDir, L"uninstaller REFUSED (AM_UPDATE_PS1 resource missing \x2014 broken build)");
                return false;
            }

            std::wstring cmd = kCmdUtf8Prologue; // the same rule as am-update.cmd (LaunchInstaller)
            cmd += L"@echo off\r\ntitle Agentmaster Uninstall\r\n";
            cmd += L"powershell -NoProfile -ExecutionPolicy Bypass -File \"%~dp0am-update.ps1\" -Uninstall";
            cmd += L" -Family " + CmdArg(family);
            cmd += L" -WaitPid " + std::to_wstring(::GetCurrentProcessId());
            cmd += L"\r\n";

            const std::wstring ps1Path = stateDir + L"\\am-update.ps1";
            const std::wstring cmdPath = stateDir + L"\\am-uninstall.cmd";
            try
            {
                std::filesystem::create_directories(std::filesystem::path{ stateDir });
            }
            catch (...)
            {
                // deliberately quiet: if the dir is truly unusable the very next WriteFileUtf8
                // fails AND logs ("file-write FAILED (temp open)"), so the failure is never silent
            }
            if (!detail::WriteFileUtf8(ps1Path, ps1) || !detail::WriteFileUtf8(cmdPath, cmd))
            {
                LogUpdate(stateDir, L"uninstaller materialize FAILED (am-update.ps1 / am-uninstall.cmd write)");
                return false;
            }
            const HINSTANCE h = ::ShellExecuteW(nullptr, L"open", cmdPath.c_str(), nullptr, stateDir.c_str(), SW_SHOWNORMAL);
            const bool launched = reinterpret_cast<INT_PTR>(h) > 32;
            LogUpdate(stateDir, launched ? L"uninstaller launched (" + family + L") \x2014 app exiting for removal" : L"uninstaller ShellExecute FAILED");
            return launched;
        }
        catch (...)
        {
            // false == "not launched": the caller must NOT quit the app (nothing is uninstalling).
            try
            {
                LogUpdate(stateDir, L"uninstaller launch CRASHED (exception \x2014 not launched)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }


    // Apply the user's choice. Returns true IFF the installer was launched (UpdateNow + installable)
    // — the caller then exits/quits. Postpone/Skip persist to settings.json (inside the envelope);
    // Remind-next-restart latches the declined-this-run marker (no durable state — the next launch asks again);
    // UpdateNow with no installable asset opens the releases page instead. Every outcome logs an
    // [update] line — this is the ONE chokepoint every prompt (startup / hourly / cog) applies
    // through, so the decision trail is complete regardless of which surface asked.
    inline bool ApplyDecision(const std::wstring& stateDir, const UpdateInfo& info, Decision d, HWND owner)
    {
        try
        {
            constexpr long long kDayMs = 24LL * 60 * 60 * 1000;
            const long long now = NowUnixMs();
            // One honest outcome line per decision: a Postpone/Skip whose PERSIST failed must not
            // read like it stuck (the user WILL be asked again — say so).
            const auto logChoice = [&](const wchar_t* what, bool persisted) {
                LogUpdate(stateDir, L"prompt " + DisplayVersion(info) + L" -> " + what + (persisted ? L"" : L" \x2014 persist FAILED, will ask again"));
            };
            switch (d)
            {
            case Decision::UpdateNow:
                if (InstallableForThisInstall(info))
                {
                    const bool launched = LaunchInstaller(stateDir, info);
                    LogUpdate(stateDir, launched ? L"prompt " + DisplayVersion(info) + L" -> Update now; installer launched \x2014 app exiting for upgrade" :
                                                   L"prompt " + DisplayVersion(info) + L" -> Update now; installer launch FAILED (resource/write/exec) \x2014 app stays open");
                    return launched;
                }
                LogUpdate(stateDir, L"prompt " + DisplayVersion(info) + L" -> Update now (no installable assets \x2014 opening releases page)");
                ::ShellExecuteW(owner, L"open", info.htmlUrl.empty() ? kReleasesPage : info.htmlUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return false;
            case Decision::PostponeTomorrow:
            {
                // The next local 08:00, not now + 24h (NextLocalMorningUnixMs). Logged with the
                // resolved span so the log alone answers "when will it ask again?".
                const long long until = NextLocalMorningUnixMs();
                const std::wstring what = L"Postpone until tomorrow " + std::to_wstring(kPostponeMorningHour) + L":00 local (in " + FormatSpanShort(until - now) + L")";
                logChoice(what.c_str(), WritePostpone(stateDir, until));
                return false;
            }
            case Decision::Postpone3:
                logChoice(L"Postpone 3d", WritePostpone(stateDir, now + 3 * kDayMs));
                return false;
            case Decision::Postpone7:
                logChoice(L"Postpone 7d", WritePostpone(stateDir, now + 7 * kDayMs));
                return false;
            case Decision::Postpone30:
                logChoice(L"Postpone 30d", WritePostpone(stateDir, now + 30 * kDayMs));
                return false;
            case Decision::Skip:
                logChoice(L"Skip this version", WriteSkip(stateDir, info.latestTag));
                return false;
            case Decision::RemindNextRestart:
            default:
                MarkDeclinedThisRun(info.latestTag); // startup + hourly checks fully off until the next launch
                LogUpdate(stateDir, L"prompt " + DisplayVersion(info) + L" -> Remind me next restart (startup + hourly checks off until the next launch; the cog's manual check stays live)");
                return false;
            }
        }
        catch (...)
        {
            // Never let a decision crash the caller (the cog invokes this straight off a UI
            // lambda). Latch the tag like a decline so a persistently-failing path can't decay into
            // an hourly nag loop; the next LAUNCH asks again. false == installer not launched, so
            // the caller keeps the app open.
            MarkDeclinedThisRun(info.latestTag);
            try
            {
                LogUpdate(stateDir, L"decision apply CRASHED (exception \x2014 treated as remind-next-restart)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    // ============================ channel gate ============================

    /// <summary>
    /// How the running package is registered, as far as the updater cares: whether it is a DEVELOPMENT-MODE registration — a
    /// loose layout folder registered with `Add-AppxPackage -Register`, which is what tools\Swap-AgentmasterLayout.ps1 and
    /// `amb install` make (production on the owner's PC runs that way) — and the folder it runs from.
    /// </summary>
    struct PackageRegistration
    {
        /// <summary>The package is registered in development mode (PACKAGE_PROPERTY_DEVELOPMENT_MODE): a layout folder.
        /// False for an MSIX installed from a release, for an unpackaged run, and when the read failed.</summary>
        bool layoutFolder{ false };
        /// <summary>The folder the package runs from (its install location); empty when unpackaged or unknown.</summary>
        std::wstring folder;
    };

    /// <summary>
    /// Reads the running package's registration: GetCurrentPackageInfo for the head package only, its PACKAGE_INFO flags
    /// (PACKAGE_PROPERTY_DEVELOPMENT_MODE) and path.
    /// </summary>
    /// <returns>The registration; all defaults for an unpackaged run (APPMODEL_ERROR_NO_PACKAGE) or any failure.</returns>
    /// <remarks>
    /// Never throws: a failed read is logged (an allocation failure) or silent (Windows' own error: unpackaged is the normal
    /// case) and reads as "not a layout folder", which leaves the updater exactly as it was before this rule. Plain Win32
    /// (appmodel.h, kernel32), so the EXE and the TerminalApp DLL both use it. Use CurrentPackageRegistration: this reads
    /// anew on every call.
    /// </remarks>
    inline PackageRegistration ReadCurrentPackageRegistration() noexcept
    {
        try
        {
            UINT32 length = 0;
            UINT32 count = 0;
            // The size first: a packaged process answers ERROR_INSUFFICIENT_BUFFER with the bytes it needs; an unpackaged one
            // APPMODEL_ERROR_NO_PACKAGE, which is the normal "not packaged" and reads as all defaults.
            LONG rc = ::GetCurrentPackageInfo(PACKAGE_FILTER_HEAD, &length, nullptr, &count);
            if (rc != ERROR_INSUFFICIENT_BUFFER || length == 0)
            {
                return {};
            }
            // A vector of bytes from operator new is aligned for the PACKAGE_INFO records (pointers) it receives.
            std::vector<BYTE> buffer(length);
            rc = ::GetCurrentPackageInfo(PACKAGE_FILTER_HEAD, &length, buffer.data(), &count);
            if (rc != ERROR_SUCCESS || count == 0)
            {
                return {};
            }
            const auto* info = reinterpret_cast<const PACKAGE_INFO*>(buffer.data());
            PackageRegistration registration;
            registration.layoutFolder = (info[0].flags & PACKAGE_PROPERTY_DEVELOPMENT_MODE) != 0;
            if (info[0].path)
            {
                registration.folder = info[0].path; // points into `buffer`: copied before the buffer goes
            }
            return registration;
        }
        catch (...)
        {
            // Only bad_alloc reaches here (the buffer or the path's copy).
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"package registration read CRASHED (exception \x2014 read as not a layout folder: the updater behaves as before)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return {};
        }
    }

    /// <summary>The running package's registration (ReadCurrentPackageRegistration), read once per module.</summary>
    /// <returns>The registration, the same object for the module's whole life.</returns>
    /// <remarks>
    /// Never throws: the read itself never throws, and a package's registration cannot change under a running process (a
    /// swap stops the process before it registers another folder). One copy per binary (the EXE and the DLL each read once).
    /// </remarks>
    inline const PackageRegistration& CurrentPackageRegistration() noexcept
    {
        static const PackageRegistration registration = ReadCurrentPackageRegistration();
        return registration;
    }

    /// <summary>Why this install is, or is not, on the updater's channel (UpdaterChannelVerdict).</summary>
    enum class UpdaterChannelState
    {
        /// <summary>On the channel: the release package installed from GitHub (its MSIX), a portable copy, or a run forced
        /// on with AGENTMASTER_UPDATE_STARTUP.</summary>
        On,
        /// <summary>The dev package (AgentmasterDev): no releases are published for it; a dev build updates by rebuilding.</summary>
        DevBuild,
        /// <summary>
        /// The release package registered from a layout folder (development mode: a swap, `amb install`). A layout swap
        /// updates it. A GitHub release is no update for it: swaps keep its version at the numbers it started from, so the
        /// newest release can be OLDER than the build it runs (2026-12-03: v0.9.0 of 11-13 offered to a build of 11-28),
        /// and "Update now" would remove the layout registration and install the MSIX, which `amb install` then refuses.
        /// </summary>
        LayoutFolder,
        /// <summary>An unpackaged run that is not a portable copy (the harness, tools, a local build run by its path).</summary>
        Unpackaged,
    };

    /// <summary>
    /// PURE: the updater's channel verdict for an install, from the facts that decide it.
    /// </summary>
    /// <param name="forced">AGENTMASTER_UPDATE_STARTUP is set (forces the channel on, to exercise the flow from any build).</param>
    /// <param name="packaged">The process runs with a package identity.</param>
    /// <param name="devPackage">That package is the dev identity (AgentmasterDev).</param>
    /// <param name="layoutFolder">That package is registered in development mode, from a layout folder.</param>
    /// <param name="portableTarget">An unpackaged run is a portable copy that updates in place (IsPortableUpdateTarget).</param>
    /// <returns>The state; only UpdaterChannelState::On checks GitHub and prompts.</returns>
    /// <remarks>
    /// The dev package outranks a layout folder: every dev install is one, and the dev note says what applies to it. The
    /// harness pins every row (TestUpdaterVersionLogic).
    /// </remarks>
    inline constexpr UpdaterChannelState UpdaterChannelVerdict(bool forced, bool packaged, bool devPackage, bool layoutFolder, bool portableTarget) noexcept
    {
        if (forced)
        {
            return UpdaterChannelState::On;
        }
        if (packaged)
        {
            if (devPackage)
            {
                return UpdaterChannelState::DevBuild;
            }
            return layoutFolder ? UpdaterChannelState::LayoutFolder : UpdaterChannelState::On;
        }
        return portableTarget ? UpdaterChannelState::On : UpdaterChannelState::Unpackaged;
    }

    /// <summary>
    /// PURE: whether an install in <paramref name="state"/> keeps the running stamp (RunningStampKeeper): the updater's
    /// channel (its startup check reads the stamp for "quiet after a restart") and a layout folder (its startup line says
    /// how the previous run ended, the clue that tells a crash, a kill or a swap's stop from a normal close).
    /// </summary>
    /// <param name="state">The channel state.</param>
    /// <returns>True for On and LayoutFolder.</returns>
    inline constexpr bool StateKeepsRunningStamp(UpdaterChannelState state) noexcept
    {
        return state == UpdaterChannelState::On || state == UpdaterChannelState::LayoutFolder;
    }

    /// <summary>
    /// PURE: the note the cog's update row shows off the updater's channel, saying why nothing is offered.
    /// </summary>
    /// <param name="state">The channel state.</param>
    /// <param name="folder">The folder the package runs from (PackageRegistration::folder); only a layout folder's note
    /// names it, and an empty one is left out.</param>
    /// <returns>"" on the channel; the layout folder's note; otherwise the dev build's note (the text every install off the
    /// channel showed before layout folders had their own).</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring UpdaterChannelOffNote(UpdaterChannelState state, std::wstring_view folder)
    {
        switch (state)
        {
        case UpdaterChannelState::On:
            return {};
        case UpdaterChannelState::LayoutFolder:
        {
            std::wstring note = L"This install runs from a layout folder";
            if (!folder.empty())
            {
                note += L" (";
                note += folder;
                note += L")";
            }
            note += L": a layout swap (amb install) updates it, not a GitHub release.";
            return note;
        }
        default:
            return L"Dev build \x2014 the updater manages the Release install (rebuild to update this one).";
        }
    }

    /// <summary>This install's channel state: UpdaterChannelVerdict over the running process's facts.</summary>
    /// <returns>The state; Unpackaged (off, like an undeterminable channel before this function existed) on any failure.</returns>
    /// <remarks>Never throws; a failure is logged once per call with the gate's words.</remarks>
    inline UpdaterChannelState CurrentUpdaterChannelState() noexcept
    {
        try
        {
            const bool forced = !detail::GetEnv(L"AGENTMASTER_UPDATE_STARTUP").empty();
            const bool packaged = IsPackaged();
            // Only a packaged run asks about its registration or identity: an unpackaged one has neither.
            const bool devPackage = packaged && Profiles::IsDevPackage();
            const bool layoutFolder = packaged && CurrentPackageRegistration().layoutFolder;
            const bool portableTarget = !packaged && IsPortableUpdateTarget();
            return UpdaterChannelVerdict(forced, packaged, devPackage, layoutFolder, portableTarget);
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"channel gate CRASHED (exception \x2014 updater treated as off for this call)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return UpdaterChannelState::Unpackaged;
        }
    }

    /// <summary>Whether this run keeps the running stamp (StateKeepsRunningStamp of CurrentUpdaterChannelState).</summary>
    /// <returns>True on the updater's channel and in a layout folder.</returns>
    /// <remarks>Never throws. WindowEmperor begins the stamp and starts its heartbeat under this gate.</remarks>
    inline bool KeepsRunningStamp() noexcept
    {
        return StateKeepsRunningStamp(CurrentUpdaterChannelState());
    }

    /// <summary>The cog's note for this install off the updater's channel (UpdaterChannelOffNote of the current state).</summary>
    /// <returns>The note; "" on the channel; the dev build's note if the text could not be built.</returns>
    /// <remarks>Never throws.</remarks>
    inline std::wstring CurrentUpdaterChannelOffNote() noexcept
    {
        try
        {
            return UpdaterChannelOffNote(CurrentUpdaterChannelState(), CurrentPackageRegistration().folder);
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"channel note CRASHED (exception \x2014 the dev build's note shown)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            try
            {
                return L"Dev build \x2014 the updater manages the Release install (rebuild to update this one).";
            }
            catch (...)
            {
                return {}; // bad_alloc again: an empty note, never a throw out of a noexcept function
            }
        }
    }

    // True when THIS install is a channel the GitHub releases actually target: the published
    // RELEASE package (Agentmaster) OR a PORTABLE copy (unpackaged + the `.portable` marker — the
    // release zips, which self-update IN PLACE via the zip asset; IsPortableUpdateTarget). The
    // updater is gated to these EVERYWHERE — the startup auto-prompt AND the cog's "Check for
    // updates" + the on-open label — because dev / plain-unpackaged builds:
    //   * never publish to GitHub (there are no AgentmasterDev releases), and
    //   * carry the unstamped 0.0.1.0 manifest placeholder, so EVERY release looks "newer", and
    //   * would install the SEPARATE release family side-by-side (a different package) on "Update",
    //     not update themselves — a dev build updates by rebuilding.
    // So a dev cog must NOT present a release as a self-update (the confusing "dev checked an update").
    // AGENTMASTER_UPDATE_STARTUP forces it on so the full flow can still be exercised from a dev build.
    // A RELEASE package registered from a LAYOUT FOLDER (development mode: tools\Swap-AgentmasterLayout.ps1,
    // `amb install`) is off the channel too (UpdaterChannelState::LayoutFolder): a layout swap updates it,
    // and a GitHub release is no update for it — swaps keep its version at the numbers it started from, so
    // the newest release can be OLDER than the build it runs (2026-12-03: v0.9.0 of 11-13 offered to a build
    // of 11-28), and "Update now" would remove its registration and install the MSIX, which `amb install`
    // then refuses. It still keeps the running stamp (KeepsRunningStamp), for its startup line.
    // NOTE: a release install built locally and installed as an MSIX would also read 0.0.1.0 (only CI stamps
    // the version), so it shows "available" until it picks up a CI-published build — correct: same family,
    // real in-place update to the published release. A locally-assembled portable layout (marker, no
    // .am-version) reads 0.0.0 the same way and adopts the newest published zip on its first "Update now".
    // No-throw: this gate runs UNGUARDED on the launch path (_setupUpdateAutocheck) and in the cog;
    // an undeterminable channel reads as "not the updater channel" — the updater goes quiet, the
    // app never breaks (CurrentUpdaterChannelState logs the failure and reads it as off).
    inline bool IsUpdaterChannel()
    {
        return CurrentUpdaterChannelState() == UpdaterChannelState::On;
    }

    // ============================ check orchestration ============================

    // The shared check core, used by BOTH the startup check and the periodic (hourly) autocheck:
    // reads prefs, gates on identity + postpone + skip, checks GitHub (bounded so a slow-but-present
    // network can't wedge the caller), prompts (Update now / Postpone next-restart·tomorrow·3·7·30 / Skip), and
    // applies the choice. Returns true IFF the installer was launched — the caller must then exit the
    // process (TerminateProcess, like the single-instance handoff) so the package isn't in use while
    // it upgrades + relaunches.
    //
    // Safe to call on the MAIN thread (startup, before the message loop) OR a BACKGROUND thread (the
    // hourly autocheck): the network round-trip runs on its own worker bounded to kDeadlineMs, and the
    // prompt is a modal Win32 TaskDialog that pumps its own nested message loop (independent of XAML,
    // so a background-thread call never touches the UI thread). Never throws. `origin` tags the
    // [update] trail ("startup" / "periodic") so each hourly tick is verifiable in hooks.log.
    inline bool RunUpdateCheckAndPrompt(HWND owner, const wchar_t* origin = L"startup")
    {
        try
        {
            if (!IsUpdaterChannel())
            {
                return false; // dev / plain-unpackaged: the updater targets the RELEASE install + portable zips (see IsUpdaterChannel)
            }
            const std::wstring stateDir = Profiles::ResolveProfileDir();
            const std::wstring tag = std::wstring{ L"check (" } + origin + L")";
            const UpdatePrefs prefs = ReadPrefs(stateDir);
            const long long nowMs = NowUnixMs();
            if (prefs.postponedUntilUnixMs > nowMs)
            {
                // Still postponed: no network check, no prompt. Logged so the hourly tick stays
                // visible (the liveness proof) even while it deliberately does nothing.
                LogUpdate(stateDir, tag + L" skipped: postponed (" + FormatSpanShort(prefs.postponedUntilUnixMs - nowMs) + L" left)");
                return false;
            }
            if (const std::wstring declined = DeclinedThisRunTag(); !declined.empty())
            {
                // A decline was taken THIS RUN (startup prompt, an earlier hourly tick, or the
                // cog's prompt) — the WHOLE check is off until the next launch: no network query,
                // no prompt, even for a newer release published mid-run. Gated BEFORE the network
                // so a decline truly quiets the hourly tick, not just its prompt. The cog's
                // explicit check never passes through here, so it stays fully live.
                LogUpdate(stateDir, tag + L" skipped: declined this run (" + declined + L" \x2014 asking again next launch)");
                return false;
            }
            const Version cur = CurrentInstallVersion(); // packaged → the package version; portable → the exe-side .am-version stamp
            LogUpdate(stateDir, tag + L" begin: cur=" + VersionToString(cur) + (IsPortableUpdateTarget() ? L" (portable)" : L"") + L" prerelease=" + (prefs.allowPrerelease ? L"on" : L"off") + L" nightly=" + (prefs.allowNightly ? L"on" : L"off"));

            // Bound the TOTAL network wait so a slow-but-present network can't wedge launch: WinHTTP's
            // per-phase timeouts (resolve/connect/send/receive) could otherwise sum to ~4x, and this
            // runs synchronously before the window-restoration prompt. Run the check on a worker and
            // wait at most kDeadlineMs; if it doesn't finish, skip the prompt THIS launch (we re-check
            // next launch). The result lives in a shared_ptr so the detached worker can finish + write
            // into it harmlessly after we've moved on (no dangling reference, no leak).
            struct CheckResult
            {
                UpdateInfo info;
                std::atomic<bool> done{ false };
            };
            auto shared = std::make_shared<CheckResult>();
            std::thread([shared, cur, pre = prefs.allowPrerelease, night = prefs.allowNightly]() {
                shared->info = CheckForUpdate(cur, pre, night, 4000);
                shared->done.store(true, std::memory_order_release);
            }).detach();

            constexpr int kDeadlineMs = 6000;
            constexpr int kPollMs = 50;
            for (int waited = 0; waited < kDeadlineMs && !shared->done.load(std::memory_order_acquire); waited += kPollMs)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(kPollMs));
            }
            if (!shared->done.load(std::memory_order_acquire))
            {
                LogUpdate(stateDir, tag + L" abandoned: network slower than the 6s deadline (retry next tick/launch)");
                return false; // network too slow this launch — proceed; the detached worker self-cleans
            }
            const UpdateInfo info = shared->info; // done==true => the worker finished writing
            if (!info.checked)
            {
                LogUpdate(stateDir, tag + L" failed: " + (info.error.empty() ? std::wstring{ L"unknown" } : info.error));
                return false;
            }
            if (!info.available)
            {
                LogUpdate(stateDir, tag + L" done: up to date (latest=" + (info.latestTag.empty() ? std::wstring{ L"none" } : info.latestTag) + L")");
                return false;
            }
            if (!prefs.skippedVersion.empty() && prefs.skippedVersion == info.latestTag)
            {
                LogUpdate(stateDir, tag + L" done: " + DisplayVersion(info) + L" available but SKIPPED by the user \x2014 no prompt");
                return false; // the user skipped exactly this version
            }
            // (A this-run decline never reaches here — the presence gate above skips pre-network.)
            LogUpdate(stateDir, tag + L" done: " + DisplayVersion(info) + L" available (" + (info.isNightly ? L"NIGHTLY" : info.isPrerelease ? L"pre-release" : L"stable") + (InstallableForThisInstall(info) ? L", installable) \x2014 prompting" : L", NO installable assets) \x2014 prompting"));
            const Decision d = ShowUpdatePrompt(owner, info);
            return ApplyDecision(stateDir, info, d, owner);
        }
        catch (...)
        {
            // An update check must never throw into the caller (nor block startup). Leave a trace —
            // a silent swallow here would be the one crash the [update] trail couldn't explain.
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), std::wstring{ L"check (" } + origin + L") CRASHED (exception swallowed \x2014 flow aborted this pass)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
            return false;
        }
    }

    /// <summary>
    /// PURE: the startup line of an install off the updater's channel that keeps the running stamp (a layout folder): why
    /// nothing is offered, then how the previous run ended.
    /// </summary>
    /// <param name="note">The channel note (UpdaterChannelOffNote).</param>
    /// <param name="lastRun">The previous run's stamp (RunningStampKeeper::BeginRun's answer).</param>
    /// <param name="nowMs">The launch time, in Unix milliseconds (UTC).</param>
    /// <returns>"check (startup) off: &lt;note&gt; — &lt;DescribeLastRun&gt;", for the [update] trail.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring UpdaterOffStartupLine(std::wstring_view note, const RunningStamp& lastRun, long long nowMs)
    {
        std::wstring line = L"check (startup) off: ";
        line += note;
        line += L" \x2014 ";
        line += DescribeLastRun(lastRun, nowMs);
        return line;
    }

    /// <summary>
    /// The startup check (WindowEmperor, BEFORE the "Reopen your N windows?" prompt): clears an inherited decline, says once
    /// why an install in a layout folder checks nothing (and how its previous run ended), honors the update script's
    /// restarted-after-update marker, stays quiet for a launch within 20 minutes of the previous run (a restart), and
    /// otherwise runs the shared check and prompt.
    /// </summary>
    /// <param name="owner">The prompt's owner window (the startup passes nullptr: no window exists yet).</param>
    /// <param name="lastRun">
    /// The previous run's stamp, as RunningStampKeeper::BeginRun read it before this run wrote its own. All zeros (the
    /// default) = no earlier run known: the launch is judged as before this rule existed and may prompt.
    /// </param>
    /// <returns>True IFF the installer was launched: the caller must then exit the process (TerminateProcess).</returns>
    /// <remarks>
    /// Never throws. Runs on the main thread; the bounded worker-and-poll inside the core keeps it from wedging the launch.
    /// The quiet gate comes BEFORE any network round-trip, so a restart neither prompts nor asks GitHub — and it does NOT
    /// latch a decline: the hourly check of this run (an hour after the launch) still offers the update, as does the cog.
    /// </remarks>
    inline bool RunStartupUpdateCheck(HWND owner, const RunningStamp& lastRun = {})
    {
        // A FRESH LAUNCH always asks again — clear a declined latch INHERITED through the env block
        // (the installer's relaunch and any child-spawned instance carry the parent's env; without
        // this, a decline could outlive its process and silently kill the new run's checks too).
        MarkDeclinedThisRun(L"");
        // A release package registered from a layout folder is off the channel (UpdaterChannelState::LayoutFolder), and the
        // shared core below would return without a word. The trail says it once per launch here instead, with how the
        // previous run ended: the line that tells a crash, a kill or a swap's stop from a normal close at the next launch.
        try
        {
            if (CurrentUpdaterChannelState() == UpdaterChannelState::LayoutFolder)
            {
                LogUpdate(Profiles::ResolveProfileDir(), UpdaterOffStartupLine(CurrentUpdaterChannelOffNote(), lastRun, NowUnixMs()));
                return false;
            }
        }
        catch (...)
        {
            // bad_alloc building the line: nothing is lost but the line — off the channel, the core below does nothing.
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"layout-folder startup line CRASHED (exception \x2014 the updater stays off for this install)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
        // ...except the launch the update script itself makes after an update it did not finish (cancelled,
        // declined, failed): the user just chose to keep this version, so this run behaves as "Remind me next
        // restart" (the startup + hourly checks stay quiet; the cog's check stays live). Measured in the test
        // desktop on 2026-10-21: without it the restarted app offered the same update again at once.
        bool restartedByUpdateScript = false;
        try
        {
            const std::wstring stateDir = Profiles::ResolveProfileDir();
            if (const std::wstring tag = ConsumeRestartedAfterUpdateMarker(stateDir, NowUnixMs()); !tag.empty())
            {
                MarkDeclinedThisRun(tag);
                restartedByUpdateScript = true;
                LogUpdate(stateDir, L"check (startup) skipped: the update script started this version again after an update to " + tag +
                                        L" that did not complete (the startup + hourly checks stay quiet this run; the cog's check stays live)");
            }
        }
        catch (...)
        {
            try
            {
                LogUpdate(Profiles::ResolveProfileDir(), L"restarted-after-update marker handling CRASHED (exception \x2014 the startup check runs as usual)");
            }
            catch (...)
            {
                // logger-failed: nothing left to report through
            }
        }
        // Quiet after a restart (the owner's rule of 2026-11-16; the section above RunningStampKeeper): a launch within
        // kQuietAfterLastRunMs of the previous run offers no update. Skipped when the marker above already silenced this
        // whole run (the shared core then logs "declined this run": one reason per launch in the trail), and off the
        // updater's channel (the core returns there without a word; this gate must not log for a dev build either).
        if (!restartedByUpdateScript)
        {
            try
            {
                if (IsUpdaterChannel())
                {
                    if (const std::wstring verdict = QuietAfterLastRunVerdict(lastRun, NowUnixMs()); !verdict.empty())
                    {
                        LogUpdate(Profiles::ResolveProfileDir(), L"check (startup) skipped: " + verdict);
                        return false;
                    }
                }
            }
            catch (...)
            {
                // bad_alloc building the verdict: the rule fails OPEN — this launch is judged as before the rule existed.
                try
                {
                    LogUpdate(Profiles::ResolveProfileDir(), L"quiet-after-restart gate CRASHED (exception \x2014 the startup check runs as usual)");
                }
                catch (...)
                {
                    // logger-failed: nothing left to report through
                }
            }
        }
        return RunUpdateCheckAndPrompt(owner, L"startup");
    }

    // The periodic autocheck (WindowEmperor's hourly WM_TIMER -> a detached background thread, so
    // neither the network round-trip nor the modal prompt touch the UI thread). Identical flow +
    // gates to the startup check; a distinct name only so it reads right at the call site. Returns
    // true IFF the installer was launched — the caller then exits the process so it isn't in use.
    inline bool RunPeriodicUpdateCheck(HWND owner)
    {
        return RunUpdateCheckAndPrompt(owner, L"periodic");
    }
}

// The PARTS of this header (UPDATER.md "The prompt window"): the prompt window's release notes, and the window itself. Included HERE, after
// everything they use is declared, and only here — each refuses to compile without this macro, so no translation unit can
// include a part on its own and see half the updater. ShowUpdatePrompt above calls the window through its declaration.
#define AGENTMASTER_UPDATER_PARTS 1
#include "UpdaterReleaseNotes.h"
#include "UpdaterPromptWindow.h"
