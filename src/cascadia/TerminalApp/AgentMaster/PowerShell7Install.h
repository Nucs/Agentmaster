// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — installing PowerShell 7 from Microsoft (doc/agentmaster/POWERSHELL7.md §3).
//
// Every session runs inside PowerShell 7. On a PC without one, the user's click on Install runs this, on a thread of its own:
//   1. the version: Microsoft's own pointer to the current long-term release, else the one pinned below;
//   2. its MSI from the PowerShell project's GitHub release, with progress;
//   3. the signature: Windows must trust it, and the signer must be Microsoft Corporation under Microsoft's own root;
//   4. msiexec, silent, with administrator rights: Windows asks the user once, and that question is the only window it shows;
//   5. the installed pwsh.exe, found again (ClaudeSpawn.h FindPowerShell7).
// Nothing is downloaded and nothing asks before the user clicked.
//
// ⚠ ONLY THE 7.6 LINE HAS AN MSI. Microsoft ships 7.7 and later as MSIX and ZIP alone, so a newer long-term release can never be
// taken from here: a version outside kPowerShell7MsiLine reads as "not known" and the pinned one is installed. 7.6 is supported
// until 2028-11-14; after that this unit needs another package.
//
// The outside world (the web, the signature, the elevated run) is a struct of functions, so the harness runs every path of the
// state machine without a download and without touching the PC.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace Agentmaster
{
    /// <summary>The PowerShell line whose releases carry an MSI, with its dot: "7.6.11" belongs to it, "7.7.1" does not.</summary>
    inline constexpr std::wstring_view kPowerShell7MsiLine = L"7.6.";

    /// <summary>The version installed when Microsoft's pointer cannot be read or names a release without an MSI. Raise it with a
    /// release now and then, so that a PC behind a strict proxy does not get an old one.</summary>
    inline constexpr std::wstring_view kPowerShell7PinnedVersion = L"7.6.11";

    /// <summary>Microsoft's instructions for installing PowerShell on Windows, for a PC where this install cannot work.</summary>
    inline constexpr std::wstring_view kPowerShell7HelpUrl = L"https://learn.microsoft.com/powershell/scripting/install/install-powershell-on-windows";

    /// <summary>What the install is doing. Everything between Idle and Done / Failed runs by itself except Approval.</summary>
    enum class PowerShell7InstallStep : uint8_t
    {
        Idle, // nothing runs, nothing was tried (or the last try was forgotten)
        LookingUp, // asking Microsoft which version is current
        Downloading, // receivedBytes of totalBytes
        Checking, // the signature
        Approval, // Windows asks the user for administrator rights
        Installing, // msiexec works (it reports no progress)
        Done, // installed: exe names it
        Failed, // stopped: problem says why
    };

    /// <summary>One moment of the install, copied out for the UI.</summary>
    struct PowerShell7InstallState
    {
        /// <summary>The step.</summary>
        PowerShell7InstallStep step{ PowerShell7InstallStep::Idle };
        /// <summary>The version being installed ("7.6.11"), "" until it is known.</summary>
        std::wstring version;
        /// <summary>The bytes that have arrived (Downloading).</summary>
        uint64_t receivedBytes{ 0 };
        /// <summary>The download's size, 0 when the server did not say.</summary>
        uint64_t totalBytes{ 0 };
        /// <summary>Failed: what went wrong and what the user can do, in one to three sentences for a dialog.</summary>
        std::wstring problem;
        /// <summary>Done: the installed pwsh.exe.</summary>
        std::wstring exe;

        /// <summary>Whether the install works right now (between the click and its end).</summary>
        /// <returns>True from LookingUp to Installing.</returns>
        bool Running() const noexcept
        {
            return step != PowerShell7InstallStep::Idle && step != PowerShell7InstallStep::Done && step != PowerShell7InstallStep::Failed;
        }
    };

    /// <summary>How the elevated installer ended.</summary>
    struct PowerShell7InstallerRun
    {
        /// <summary>False when it never ran: declined, forbidden by a policy, or not startable (then `error` says which).</summary>
        bool started{ false };
        /// <summary>GetLastError of a start that failed. ERROR_CANCELLED = the user answered No.</summary>
        uint32_t error{ 0 };
        /// <summary>msiexec's exit code; 0xFFFFFFFF when it did not end within kPowerShell7InstallerMaxMs.</summary>
        uint32_t exitCode{ 0 };
    };

    /// <summary>How long msiexec may work before the install stops waiting for it. A normal run takes 10 to 40 s.</summary>
    inline constexpr uint32_t kPowerShell7InstallerMaxMs = 20u * 60u * 1000u;

    /// <summary>
    /// The outside world of the install. The shared installer gets the real functions (PowerShell7Install.cpp); the harness gives
    /// its own, so no test downloads, elevates or installs.
    /// </summary>
    struct PowerShell7InstallActions
    {
        /// <summary>The current long-term version as Microsoft's pointer names it, or "" when it could not be read (or the ask was
        /// ended by abortRequest).</summary>
        std::function<std::wstring()> latestVersion;
        /// <summary>Where the MSI of a version is kept: a file in a folder of its own (created by the call).</summary>
        std::function<std::wstring(const std::wstring& version)> fileFor;
        /// <summary>Downloads a URL into a file. `progress` gets the bytes so far and the size (0 = unknown), and answers false to stop.
        /// Returns "" on success, a plain sentence on failure; "404" exactly when the server has no such file.</summary>
        std::function<std::wstring(const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress)> download;
        /// <summary>Ends a request that is waiting for the server, from another thread, so that it returns at once.</summary>
        std::function<void()> abortRequest;
        /// <summary>"" when the file is Microsoft's own, else a sentence that says what is wrong with it. `pin` receives a handle that
        /// keeps the file from being changed or replaced until it is dropped, so what was checked is what gets installed.</summary>
        std::function<std::wstring(const std::wstring& file, std::shared_ptr<void>& pin)> signatureProblem;
        /// <summary>Runs the MSI silently with administrator rights and waits. `approved` is called once the user said Yes.</summary>
        std::function<PowerShell7InstallerRun(const std::wstring& file, void* owner, const std::function<void()>& approved)> run;
        /// <summary>The PowerShell 7 that is on the PC now, or "".</summary>
        std::function<std::wstring()> findInstalled;
        /// <summary>Deletes a downloaded file that is no longer needed. Must not throw.</summary>
        std::function<void(const std::wstring& file)> discard;
    };

    /// <summary>Reads the version out of Microsoft's pointer file.</summary>
    /// <param name="text">The file ({"ReleaseTag": "v7.6.11", …}).</param>
    /// <returns>"7.6.11"; "" for anything that is not a plain release of the line that has an MSI (a preview, 7.8, broken text).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring ParsePowerShell7Pointer(std::wstring_view text);

    /// <summary>The MSI's address on the PowerShell project's GitHub release.</summary>
    /// <param name="version">"7.6.11".</param>
    /// <param name="architecture">"x64", "arm64" or "x86" (PowerShell7MsiArchitecture).</param>
    /// <returns>The https URL.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring PowerShell7MsiUrl(std::wstring_view version, std::wstring_view architecture);

    /// <summary>The MSI that fits this PC: its own processor, not the one this process was built for (an x64 Agentmaster runs on an
    /// ARM PC, and the ARM PowerShell is the faster one there).</summary>
    /// <returns>"arm64", "x86" or "x64" (also when Windows does not say).</returns>
    std::wstring PowerShell7MsiArchitecture() noexcept;

    /// <summary>Why a finished or refused installer run counts as a failure, for the dialog.</summary>
    /// <param name="run">The run.</param>
    /// <returns>"" when PowerShell is installed (exit codes 0 and 3010, "restart needed"), else one to two sentences.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring PowerShell7RunProblem(const PowerShell7InstallerRun& run);

    /// <summary>What the dialog says under its progress bar.</summary>
    /// <param name="state">The moment.</param>
    /// <returns>"Downloading PowerShell 7.6.11: 43 of 113 MB", "Checking Microsoft's signature…" and so on; "" for Idle.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring PowerShell7ProgressText(const PowerShell7InstallState& state);

    /// <summary>How far the bar stands. Only the download has a measure; the other steps keep the bar moving without one.</summary>
    /// <param name="state">The moment.</param>
    /// <returns>0 to 100 while downloading with a known size, else a negative number (= show the bar as "working").</returns>
    double PowerShell7ProgressPercent(const PowerShell7InstallState& state) noexcept;

    /// <summary>
    /// The install as a state machine on a worker thread. One per process (SharedPowerShell7Installer): two windows that both offer
    /// it watch the same run.
    /// </summary>
    /// <remarks>
    /// Thread-safe. Listeners are called on the WORKER thread after every change (a download reports at most ten times a second), so a
    /// window marshals to its own thread and reads State() there. A download that passed the signature check is kept while the user
    /// declines Windows' question, so trying again asks at once instead of downloading 113 MB a second time.
    /// </remarks>
    class PowerShell7Installer
    {
    public:
        /// <summary>Creates it idle.</summary>
        /// <param name="actions">The outside world; every member must be set.</param>
        explicit PowerShell7Installer(PowerShell7InstallActions actions);
        /// <summary>Aborts a download, waits for the worker, and discards a kept file. The shared one is never destroyed: the app
        /// ends by TerminateProcess, and an msiexec that runs then goes on by itself.</summary>
        ~PowerShell7Installer();
        PowerShell7Installer(const PowerShell7Installer&) = delete;
        PowerShell7Installer& operator=(const PowerShell7Installer&) = delete;

        /// <summary>Starts the install, or tries again after a failure. Does nothing while one runs. ⚠ Never from a listener: it waits
        /// for the last worker, and a listener runs on that worker.</summary>
        /// <param name="ownerWindow">The window (HWND) the user clicked in. Windows shows its question in front of it; without one the
        /// question can wait unseen as a flashing taskbar button.</param>
        /// <returns>True when a run was started; false when one runs already or no thread could be made (then the state is Failed).</returns>
        bool Start(void* ownerWindow) noexcept;
        /// <summary>Stops a lookup or a download, and goes back to Idle. From Windows' question on, only the user's answer there and
        /// msiexec itself decide, and this does nothing.</summary>
        void Cancel() noexcept;
        /// <summary>Back to Idle after Done or Failed, and deletes a kept download. The dialog calls it when the user leaves a failure.
        /// Does nothing while the install runs.</summary>
        void Forget() noexcept;
        /// <summary>The moment, copied.</summary>
        /// <returns>The state.</returns>
        /// <exception cref="std::bad_alloc">If its texts cannot be copied.</exception>
        PowerShell7InstallState State() const;
        /// <summary>Registers a listener for every change.</summary>
        /// <param name="changed">Called on the worker thread (or on the thread that calls Start, Cancel or Forget), never under a lock.</param>
        /// <returns>The token RemoveListener takes.</returns>
        /// <exception cref="std::bad_alloc">If it cannot be stored.</exception>
        uint64_t AddListener(std::function<void()> changed);
        /// <summary>Removes a listener. One that is being called right now still finishes.</summary>
        /// <param name="token">AddListener's result; an unknown one is ignored.</param>
        void RemoveListener(uint64_t token) noexcept;

    private:
        /// <summary>The worker: the whole install, step by step.</summary>
        /// <param name="ownerWindow">Start's window.</param>
        void _Run(void* ownerWindow);
        /// <summary>Downloads the version's MSI; a release without one falls back to the pinned version.</summary>
        /// <param name="version">In: the wanted version. Out: the one downloaded.</param>
        /// <param name="file">Receives the file.</param>
        /// <returns>"" on success, else the problem.</returns>
        std::wstring _Download(std::wstring& version, std::wstring& file);
        /// <summary>Changes the state under the lock and tells the listeners after it.</summary>
        /// <param name="change">The change.</param>
        void _Set(const std::function<void(PowerShell7InstallState&)>& change);
        /// <summary>Calls every listener, outside the lock. A listener that throws is logged and the others still run.</summary>
        void _Notify() noexcept;
        /// <summary>Failed, in words that fit any exception. Never leaves the state "running".</summary>
        void _FailUnexpectedly() noexcept;

        PowerShell7InstallActions _actions;
        /// <summary>Guards everything below except _cancel.</summary>
        mutable std::mutex _mtx;
        PowerShell7InstallState _state;
        std::vector<std::pair<uint64_t, std::function<void()>>> _listeners;
        uint64_t _nextListener{ 1 };
        /// <summary>A checked download kept for another try, with its version; "" = none.</summary>
        std::wstring _keptFile;
        std::wstring _keptVersion;
        std::thread _worker;
        /// <summary>Set by Cancel; the worker looks at it between two steps and at every progress report.</summary>
        std::atomic<bool> _cancel{ false };
    };

    /// <summary>The app's one installer, with the real actions.</summary>
    /// <returns>It; lives as long as the process.</returns>
    PowerShell7Installer& SharedPowerShell7Installer();

    /// <summary>
    /// Whether a file is signed by Microsoft: Windows trusts the signature, the signer's organization is Microsoft Corporation, and
    /// the certificate chain ends at a Microsoft root. Public for the harness, which tries it on real files.
    /// </summary>
    /// <param name="file">The file.</param>
    /// <param name="pin">Receives an open handle that lets others read the file but not change, replace or delete it. Keep it until
    /// the file was used: without it another program could swap the file between this check and the elevated installer.</param>
    /// <returns>"" when it is Microsoft's, else a sentence that says what is wrong.</returns>
    /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
    std::wstring MicrosoftSignatureProblem(const std::wstring& file, std::shared_ptr<void>& pin);

    /// <summary>
    /// Downloads an https URL into a file, following redirects (GitHub sends every release download to its storage host). Public for
    /// the check that runs it against the real server.
    /// </summary>
    /// <param name="url">The address. Anything but https is refused, and so is a redirect to it.</param>
    /// <param name="file">The file, replaced when it exists. Left behind only when the whole body arrived.</param>
    /// <param name="progress">Gets the bytes so far and the size (0 = the server did not say), and answers false to stop.</param>
    /// <returns>"" on success, "404" when the server has no such file, else a sentence for the user.</returns>
    /// <exception cref="std::bad_alloc">If a buffer cannot be allocated.</exception>
    std::wstring DownloadHttpsFile(const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress);
}
