// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: POWERSHELL 7 (POWERSHELL7.md): the search for it (ClaudeSpawn.cpp FindPowerShell7In, on
// scratch folders with made-up versions), and the install (PowerShell7Install.cpp) as a state machine whose outside world is
// replaced, so no test downloads, elevates or installs. The signature check runs on real files of this PC.
#include "m5_tests.h"

#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "../PowerShell7Install.h"

namespace fs = std::filesystem;

namespace
{
    /// <summary>Files that stand for PowerShells: each path with the version the test says it has (0 = the file says none).</summary>
    class FakePowerShells
    {
    public:
        /// <summary>Makes a scratch folder.</summary>
        FakePowerShells() :
            root{ fs::temp_directory_path() / (L"am-pwsh7-" + std::to_wstring(::GetCurrentProcessId())) }
        {
            fs::create_directories(root);
        }
        /// <summary>Removes it.</summary>
        ~FakePowerShells()
        {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
        FakePowerShells(const FakePowerShells&) = delete;
        FakePowerShells& operator=(const FakePowerShells&) = delete;

        /// <summary>Creates one.</summary>
        /// <param name="file">Its path under the scratch folder.</param>
        /// <param name="major">Its version; 0 = none can be read.</param>
        /// <param name="minor">Its version.</param>
        /// <param name="build">Its version.</param>
        /// <returns>The full path.</returns>
        std::wstring Add(const std::wstring& file, uint16_t major, uint16_t minor = 0, uint16_t build = 0)
        {
            const fs::path path = root / file;
            fs::create_directories(path.parent_path());
            std::ofstream{ path } << "x";
            ClaudeFileVersion version;
            version.major = major;
            version.minor = minor;
            version.build = build;
            _versions[path.wstring()] = version;
            return path.wstring();
        }

        /// <summary>The search over these files.</summary>
        /// <param name="overridePath">The path from Settings.</param>
        /// <param name="places">Where to look.</param>
        /// <returns>The result.</returns>
        PowerShell7Found Find(std::wstring_view overridePath, const PowerShell7Places& places) const
        {
            return FindPowerShell7In(overridePath, places, [this](const std::wstring& path) -> std::optional<ClaudeFileVersion> {
                const auto it = _versions.find(path);
                return it == _versions.end() || it->second.major == 0 ? std::nullopt : std::optional<ClaudeFileVersion>{ it->second };
            });
        }

        /// <summary>The scratch folder.</summary>
        fs::path root;

    private:
        std::map<std::wstring, ClaudeFileVersion> _versions;
    };

    /// <summary>Where PowerShell 7 is found, and what is never taken for it.</summary>
    void SearchRules()
    {
        FakePowerShells pc;
        CHECK(pc.Find({}, {}).exe.empty(), "search: an empty PC has none");

        const auto six = pc.Add(L"six\\pwsh.exe", 6, 2, 7);
        const auto seven = pc.Add(L"seven\\pwsh.exe", 7, 4, 6);
        const auto old = pc.Add(L"v1.0\\powershell.exe", 10, 0, 26100);
        PowerShell7Places path;
        path.pathFolders = { L"", L"  ", (pc.root / L"nowhere").wstring(), (pc.root / L"v1.0").wstring(), (pc.root / L"six").wstring(), L"\"" + (pc.root / L"seven").wstring() + L"\"" };
        const auto onPath = pc.Find({}, path);
        CHECK(onPath.exe == seven && onPath.where == L"on PATH" && onPath.version && onPath.version->minor == 4, "search: PATH, past Windows PowerShell and PowerShell 6, a quoted folder too");
        path.pathFolders.pop_back();
        CHECK(pc.Find({}, path).exe.empty(), "search: PowerShell 6 and Windows PowerShell alone are not enough");

        PowerShell7Places both;
        both.pathFolders = { (pc.root / L"seven").wstring() };
        const auto mine = pc.Add(L"zip\\pwsh.exe", 7, 6, 11);
        CHECK(pc.Find(mine, both).exe == mine && pc.Find(mine, both).where == L"set in Settings", "search: the path from Settings wins over PATH");
        CHECK(pc.Find(old, both).exe == seven, "search: ...but never Windows PowerShell, whose version number (10.0) looks newer");
        CHECK(pc.Find(six, both).exe == seven, "search: ...nor PowerShell 6");
        CHECK(pc.Find((pc.root / L"gone\\pwsh.exe").wstring(), both).exe == seven, "search: a path that is gone is passed over, and the search goes on");
        CHECK(pc.Find((pc.root / L"seven").wstring(), both).exe == seven && pc.Find((pc.root / L"seven").wstring(), {}).exe.empty(), "search: a folder is no pwsh.exe");

        // Microsoft's own layout: one folder per version.
        pc.Add(L"pf\\PowerShell\\6\\pwsh.exe", 6, 2, 7);
        const auto preview = pc.Add(L"pf\\PowerShell\\7-preview\\pwsh.exe", 7, 9, 0);
        PowerShell7Places installed;
        installed.versionFolders = { (pc.root / L"missing").wstring(), (pc.root / L"pf\\PowerShell").wstring(), (pc.root / L"x86\\PowerShell").wstring() };
        CHECK(pc.Find({}, installed).exe == preview, "search: a preview is taken when there is nothing else");
        const auto stable = pc.Add(L"pf\\PowerShell\\7\\pwsh.exe", 7, 6, 11);
        pc.Add(L"x86\\PowerShell\\7\\pwsh.exe", 7, 8, 0);
        const auto found = pc.Find({}, installed);
        CHECK(found.exe == stable && found.where == L"in Program Files", "search: a stable one comes before a newer preview, and Program Files before the 32-bit one");
        const auto newer = pc.Add(L"pf\\PowerShell\\7.10\\pwsh.exe", 7, 10, 1);
        CHECK(pc.Find({}, installed).exe == newer, "search: of two stable ones the newest, by number (7.10 after 7.6)");

        // One whose installer is still copying is there, but cannot run yet: the search passes over it, wherever it meets it.
        PowerShell7Places busy = installed;
        busy.pathFolders = { (pc.root / L"pf\\PowerShell\\7.10").wstring() };
        CHECK(pc.Find({}, busy).where == L"on PATH", "search: PATH may name the installed one");
        busy.unfinished = [&newer](const std::wstring& exe) { return exe == newer; };
        CHECK(pc.Find({}, busy).exe == stable, "search: one whose installer is still at work is passed over, on PATH and in its folder");
        busy.unfinished = [&pc](const std::wstring& exe) { return exe.rfind((pc.root / L"pf").wstring(), 0) == 0 || exe.rfind((pc.root / L"x86").wstring(), 0) == 0; };
        CHECK(pc.Find({}, busy).exe.empty() && pc.Find(newer, busy).exe.empty(), "search: ...and with no other there is none, even when Settings names it");
        CHECK(!PowerShell7Usable(newer + L".gone") && PowerShell7Usable(newer), "search: one found earlier is used while it is there");

        // Single files: the Store's alias says no version and is taken.
        PowerShell7Places files;
        const auto alias = pc.Add(L"WindowsApps\\pwsh.exe", 0);
        files.files = { { L"nowhere", L"" }, { L"registered", (pc.root / L"six\\pwsh.exe").wstring() }, { L"from the Microsoft Store", alias } };
        const auto store = pc.Find({}, files);
        CHECK(store.exe == alias && !store.version && store.where == L"from the Microsoft Store", "search: the Store's alias, which carries no version");

        const auto real = FindPowerShell7({});
        if (real.exe.empty())
        {
            std::wprintf(L"  [info] this PC has no PowerShell 7\n");
        }
        else
        {
            std::wprintf(L"  [info] this PC's PowerShell 7: %s (%s)\n", real.exe.c_str(), real.where.c_str());
            CHECK(::GetFileAttributesW(real.exe.c_str()) != INVALID_FILE_ATTRIBUTES && (!real.version || real.version->major >= 7), "search: the real one is there, and is a 7");
        }
    }

    /// <summary>The small pure parts: the pointer, the address, the words.</summary>
    void InstallWords()
    {
        const auto pointer = [](const wchar_t* tag) {
            return ParsePowerShell7Pointer(L"{ \"ReleaseDate\": \"2026-12-08T19:49:42Z\", \"ReleaseTag\": \"" + std::wstring{ tag } + L"\" }");
        };
        CHECK(pointer(L"v7.6.11") == L"7.6.11" && pointer(L"7.6.2") == L"7.6.2", "pointer: a release of the line that has an MSI");
        CHECK(pointer(L"v7.8.0").empty() && pointer(L"v7.60.1").empty() && pointer(L"v7.6.0-rc.1").empty() && pointer(L"v7.6.").empty() && pointer(L"v7.6.11/../x").empty() && pointer(L"").empty(), "pointer: nothing else (no MSI, a preview, no number)");
        CHECK(ParsePowerShell7Pointer(L"<html>").empty() && ParsePowerShell7Pointer(L"{}").empty() && ParsePowerShell7Pointer(L"").empty(), "pointer: a page instead of the file");
        CHECK(pointer((L"v" + std::wstring{ kPowerShell7PinnedVersion }).c_str()) == kPowerShell7PinnedVersion, "pointer: the pinned version belongs to that line itself");
        CHECK(PowerShell7MsiUrl(L"7.6.11", L"x64") == L"https://github.com/PowerShell/PowerShell/releases/download/v7.6.11/PowerShell-7.6.11-win-x64.msi", "url: Microsoft's release");
        const auto architecture = PowerShell7MsiArchitecture();
        CHECK(architecture == L"x64" || architecture == L"arm64" || architecture == L"x86", "url: an architecture that exists");

        const auto ended = [](uint32_t code) { return PowerShell7RunProblem({ true, 0, code }); };
        CHECK(ended(0).empty() && ended(3010).empty() && ended(1641).empty(), "exit: installed, also when a restart is due");
        CHECK(ended(1618).find(L"Another installation") == 0 && ended(1602) == L"The installation was cancelled." && ended(1625).find(L"rules") != std::wstring::npos, "exit: the codes with words of their own");
        CHECK(ended(1603).find(L"error 1603") != std::wstring::npos && ended(1603).find(L"install.log") != std::wstring::npos, "exit: any other names its number and the log");
        CHECK(ended(0xFFFFFFFFu).find(L"20 minutes") != std::wstring::npos, "exit: one that never ended");
        CHECK(PowerShell7RunProblem({ false, ERROR_CANCELLED, 0 }).find(L"declined") != std::wstring::npos && PowerShell7RunProblem({ false, 5, 0 }).find(L"error 5") != std::wstring::npos, "exit: never started");

        PowerShell7InstallState state;
        CHECK(PowerShell7ProgressText(state).empty() && !state.Running() && PowerShell7ProgressPercent(state) < 0, "progress: nothing at rest");
        state.step = PowerShell7InstallStep::Downloading;
        state.version = L"7.6.11";
        CHECK(PowerShell7ProgressText(state) == L"Downloading PowerShell 7.6.11\x2026", "progress: before the server answered");
        state.receivedBytes = 43ull * 1024 * 1024;
        CHECK(PowerShell7ProgressText(state) == L"Downloading PowerShell 7.6.11: 43 MB" && PowerShell7ProgressPercent(state) < 0, "progress: a download without a size");
        state.totalBytes = 86ull * 1024 * 1024;
        CHECK(PowerShell7ProgressText(state) == L"Downloading PowerShell 7.6.11: 43 of 86 MB" && PowerShell7ProgressPercent(state) == 50.0 && state.Running(), "progress: half of it");
        state.receivedBytes = state.totalBytes * 2;
        CHECK(PowerShell7ProgressPercent(state) == 100.0, "progress: never past the end");
        state.step = PowerShell7InstallStep::Failed;
        state.problem = L"No.";
        CHECK(PowerShell7ProgressText(state) == L"No." && !state.Running(), "progress: a failure says its problem");
    }

    /// <summary>A made-up outside world, with what the installer did in it.</summary>
    struct FakeWorld
    {
        std::wstring latest{ L"7.6.9" };
        /// <summary>The answer of each download, by version; "" = it works.</summary>
        std::map<std::wstring, std::wstring> downloads;
        std::wstring signature;
        PowerShell7InstallerRun run{ true, 0, 0 };
        std::wstring installed{ L"C:\\Program Files\\PowerShell\\7\\pwsh.exe" };
        /// <summary>True = the download waits until it is aborted; true for `slowLookup` = the version question does.</summary>
        bool slowDownload{ false };
        bool slowLookup{ false };
        bool throwInRun{ false };

        std::vector<std::wstring> log; // what happened, in order (only the worker writes it while an install runs)
        std::weak_ptr<void> pin;
        std::mutex mutex;
        std::condition_variable changed;
        bool aborted{ false };
        bool waiting{ false };

        /// <summary>Waits until the abort comes (or 10 s pass, which the checks then notice).</summary>
        void WaitForAbort()
        {
            std::unique_lock lk{ mutex };
            waiting = true;
            changed.notify_all();
            changed.wait_for(lk, std::chrono::seconds{ 10 }, [this] { return aborted; });
            waiting = false;
            aborted = false;
        }

        /// <summary>Waits until something waits for the abort.</summary>
        void WaitUntilWaiting()
        {
            std::unique_lock lk{ mutex };
            changed.wait_for(lk, std::chrono::seconds{ 10 }, [this] { return waiting; });
        }

        /// <summary>The actions on this world.</summary>
        /// <returns>They.</returns>
        PowerShell7InstallActions Actions()
        {
            PowerShell7InstallActions a;
            a.latestVersion = [this] {
                log.push_back(L"ask");
                if (slowLookup)
                {
                    WaitForAbort();
                    return std::wstring{};
                }
                return latest;
            };
            a.fileFor = [](const std::wstring& version) { return L"msi " + version; };
            a.download = [this](const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress) {
                log.push_back(L"download " + file);
                const std::wstring version = file.substr(4);
                if (url != PowerShell7MsiUrl(version, PowerShell7MsiArchitecture()))
                {
                    return std::wstring{ L"wrong url" };
                }
                progress(0, 100);
                if (slowDownload)
                {
                    WaitForAbort();
                    return std::wstring{ L"The connection broke off." }; // what an aborted request reports
                }
                progress(100, 100);
                const auto it = downloads.find(version);
                return it == downloads.end() ? std::wstring{} : it->second;
            };
            a.abortRequest = [this] {
                std::lock_guard lk{ mutex };
                aborted = true;
                changed.notify_all();
            };
            a.signatureProblem = [this](const std::wstring& file, std::shared_ptr<void>& held) {
                log.push_back(L"check " + file);
                held = std::make_shared<int>(1);
                pin = held;
                return signature;
            };
            a.run = [this](const std::wstring& file, void* owner, const std::function<void()>& approved) {
                log.push_back(std::wstring{ pin.expired() ? L"run UNPINNED " : L"run " } + file + (owner ? L" owned" : L""));
                if (throwInRun)
                {
                    throw std::runtime_error{ "made up" };
                }
                if (run.started)
                {
                    approved();
                }
                return run;
            };
            a.findInstalled = [this] {
                log.push_back(L"find");
                return installed;
            };
            a.discard = [this](const std::wstring& file) { log.push_back(L"discard " + file); };
            return a;
        }
    };

    /// <summary>Waits for an installer to stop working.</summary>
    /// <param name="installer">The installer.</param>
    /// <returns>Its state then.</returns>
    PowerShell7InstallState Finish(PowerShell7Installer& installer)
    {
        for (int i = 0; i < 1500 && installer.State().Running(); ++i)
        {
            ::Sleep(10);
        }
        return installer.State();
    }

    /// <summary>Compares the world's log. A function, because CHECK is a macro and splits at the commas of a braced list.</summary>
    /// <param name="world">The world.</param>
    /// <param name="expected">What must have happened, in order.</param>
    /// <returns>True when it did; a difference is printed.</returns>
    bool Did(const FakeWorld& world, std::initializer_list<const wchar_t*> expected)
    {
        const std::vector<std::wstring> wanted{ expected.begin(), expected.end() };
        if (world.log != wanted)
        {
            for (const auto& line : world.log)
            {
                std::wprintf(L"    did: %s\n", line.c_str());
            }
        }
        return world.log == wanted;
    }

    /// <summary>The install, end to end and through every way out.</summary>
    void InstallPaths()
    {
        int window = 0;
        {
            FakeWorld world;
            PowerShell7Installer installer{ world.Actions() };
            std::mutex seenMutex;
            std::vector<PowerShell7InstallStep> steps;
            installer.AddListener([] { throw std::runtime_error{ "a bad listener" }; });
            const auto token = installer.AddListener([&] {
                const auto step = installer.State().step;
                std::lock_guard lk{ seenMutex };
                if (steps.empty() || steps.back() != step)
                {
                    steps.push_back(step);
                }
            });
            CHECK(installer.Start(&window), "install: started");
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Done && end.exe == world.installed && end.version == L"7.6.9", "install: done, with the pwsh.exe that was found");
            CHECK(Did(world, { L"ask", L"download msi 7.6.9", L"check msi 7.6.9", L"run msi 7.6.9 owned", L"discard msi 7.6.9", L"find" }), "install: every step once, in order, the file pinned while it is used");
            CHECK(world.pin.expired(), "install: ...and let go afterwards");
            {
                std::lock_guard lk{ seenMutex };
                using S = PowerShell7InstallStep;
                CHECK((steps == std::vector<S>{ S::LookingUp, S::Downloading, S::Checking, S::Approval, S::Installing, S::Done }), "install: a listener hears every step, a throwing one beside it or not");
                steps.clear();
            }
            installer.RemoveListener(token);
            installer.Forget();
            CHECK(installer.State().step == PowerShell7InstallStep::Idle && steps.empty(), "install: forgotten, and a removed listener hears nothing");
        }
        {
            FakeWorld world;
            world.latest.clear();
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            CHECK(Finish(installer).version == kPowerShell7PinnedVersion, "install: without Microsoft's pointer the pinned version");
        }
        {
            FakeWorld world;
            world.latest = L"7.6.99";
            world.downloads[L"7.6.99"] = L"404";
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Done && end.version == kPowerShell7PinnedVersion, "install: a release without an MSI gives way to the pinned one");
        }
        {
            FakeWorld world;
            world.downloads[L"7.6.9"] = L"The disk is full.";
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Failed && end.problem == L"The disk is full.", "install: a download that failed says why");
            CHECK(Did(world, { L"ask", L"download msi 7.6.9" }), "install: ...and nothing runs after it");
        }
        {
            FakeWorld world;
            world.signature = L"It is signed by somebody else.";
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Failed && end.problem == L"It is signed by somebody else. Nothing was installed.", "install: a file that is not Microsoft's is refused");
            CHECK(Did(world, { L"ask", L"download msi 7.6.9", L"check msi 7.6.9", L"discard msi 7.6.9" }), "install: ...never run, and deleted");
        }
        {
            // The user says No to Windows, then tries again: 113 MB are not downloaded twice, but they are checked twice.
            FakeWorld world;
            world.run = { false, ERROR_CANCELLED, 0 };
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            CHECK(Finish(installer).problem.find(L"declined") != std::wstring::npos && world.pin.expired(), "install: declined at Windows' question");
            world.log.clear();
            world.run = { true, 0, 3010 };
            installer.Start(nullptr);
            CHECK(Finish(installer).step == PowerShell7InstallStep::Done, "install: ...and approved at the next try");
            CHECK(Did(world, { L"check msi 7.6.9", L"run msi 7.6.9", L"discard msi 7.6.9", L"find" }), "install: ...with the same file, checked again");

            world.log.clear();
            world.run = { false, ERROR_CANCELLED, 0 };
            installer.Start(nullptr);
            Finish(installer);
            installer.Forget();
            CHECK(world.log.back() == L"discard msi 7.6.9", "install: leaving a declined install deletes its file");
        }
        {
            FakeWorld world;
            world.run = { true, 0, 1603 };
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            CHECK(Finish(installer).problem.find(L"1603") != std::wstring::npos && world.log.back() == L"discard msi 7.6.9", "install: Windows Installer's own failure");
        }
        {
            FakeWorld world;
            world.installed.clear();
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            CHECK(Finish(installer).step == PowerShell7InstallStep::Failed, "install: success without a pwsh.exe is no success");
        }
        {
            FakeWorld world;
            world.slowDownload = true;
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            world.WaitUntilWaiting();
            CHECK(!installer.Start(nullptr) && installer.State().step == PowerShell7InstallStep::Downloading, "cancel: a second click while it works starts nothing");
            installer.Forget();
            CHECK(installer.State().Running(), "cancel: ...and forgetting does nothing either");
            installer.Cancel();
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Idle && end.problem.empty(), "cancel: a waiting download ends at once, and that is no failure");
            world.slowDownload = false;
            installer.Start(nullptr);
            CHECK(Finish(installer).step == PowerShell7InstallStep::Done, "cancel: the next click starts over");
            installer.Cancel();
            CHECK(installer.State().step == PowerShell7InstallStep::Done, "cancel: a finished install stays finished");
        }
        {
            FakeWorld world;
            world.slowLookup = true;
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            world.WaitUntilWaiting();
            installer.Cancel();
            CHECK(Finish(installer).step == PowerShell7InstallStep::Idle && Did(world, { L"ask" }), "cancel: while the version is asked, and nothing is downloaded");
        }
        {
            FakeWorld world;
            world.throwInRun = true;
            PowerShell7Installer installer{ world.Actions() };
            installer.Start(nullptr);
            const auto end = Finish(installer);
            CHECK(end.step == PowerShell7InstallStep::Failed && !end.problem.empty(), "install: an exception ends in a failure with words, never in a crash");
            world.throwInRun = false;
            installer.Start(nullptr);
            CHECK(Finish(installer).step == PowerShell7InstallStep::Done, "install: ...and the next try works");
        }
        {
            FakeWorld world;
            world.slowDownload = true;
            {
                PowerShell7Installer installer{ world.Actions() };
                installer.Start(nullptr);
                world.WaitUntilWaiting();
            }
            CHECK(world.log.back() == L"download msi 7.6.9", "install: destroyed in the middle of a download, it stops it and returns");
        }
    }

    /// <summary>The signature check on real files, and what the pin forbids.</summary>
    void Signatures()
    {
        std::shared_ptr<void> pin;
        CHECK(MicrosoftSignatureProblem(L"C:\\no\\such\\file.msi", pin).find(L"could not be opened") != std::wstring::npos && !pin, "signature: a missing file");
        wchar_t self[MAX_PATH * 2];
        const DWORD selfLength = ::GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
        CHECK(selfLength > 0 && MicrosoftSignatureProblem(self, pin).find(L"does not trust") != std::wstring::npos && !pin, "signature: this unsigned exe is refused");

        const std::wstring git = L"C:\\Program Files\\Git\\cmd\\git.exe";
        if (::GetFileAttributesW(git.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            const auto problem = MicrosoftSignatureProblem(git, pin);
            CHECK(!problem.empty() && !pin, "signature: a file somebody else signed is refused, however trusted");
            std::wprintf(L"  [info] git.exe: %s\n", problem.c_str());
        }

        const auto pwsh = FindPowerShell7({});
        if (pwsh.exe.empty() || !pwsh.version)
        {
            std::wprintf(L"  [skip] no PowerShell 7 file here: Microsoft's own signature was not checked\n");
            return;
        }
        const fs::path copy = fs::temp_directory_path() / (L"am-signed-" + std::to_wstring(::GetCurrentProcessId()) + L".exe");
        std::error_code ec;
        fs::copy_file(pwsh.exe, copy, fs::copy_options::overwrite_existing, ec);
        const auto problem = MicrosoftSignatureProblem(copy.wstring(), pin);
        if (!problem.empty())
        {
            std::wprintf(L"    pwsh.exe: %s\n", problem.c_str());
        }
        CHECK(problem.empty() && pin, "signature: Microsoft's pwsh.exe is accepted");
        CHECK(!::DeleteFileW(copy.c_str()) && !::MoveFileExW(copy.c_str(), (copy.wstring() + L".x").c_str(), MOVEFILE_REPLACE_EXISTING), "pin: nobody can delete or replace the checked file");
        const HANDLE writer = ::CreateFileW(copy.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(writer == INVALID_HANDLE_VALUE, "pin: ...or write into it");
        const HANDLE reader = ::CreateFileW(copy.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(reader != INVALID_HANDLE_VALUE, "pin: ...while an installer can read it");
        if (reader != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(reader);
        }
        pin.reset();
        {
            std::fstream file{ copy, std::ios::binary | std::ios::in | std::ios::out };
            file.seekp(4096);
            file.put('!'); // one byte changed
        }
        CHECK(!MicrosoftSignatureProblem(copy.wstring(), pin).empty() && !pin, "signature: one changed byte, and it is refused");
        CHECK(fs::remove(copy, ec), "pin: a refused file is free again");
    }
}

void TestPowerShell7()
{
    std::wprintf(L"PowerShell 7 (finding it, installing it):\n");
    SearchRules();
    InstallWords();
    InstallPaths();
    Signatures();

    const fs::path file = fs::temp_directory_path() / L"am-no-http.bin";
    CHECK(DownloadHttpsFile(L"http://example.com/x", file.wstring(), [](uint64_t, uint64_t) { return true; }).find(L"not an https") != std::wstring::npos && !fs::exists(file) && !fs::exists(file.wstring() + L".part"),
          "download: plain http is refused, and nothing is left behind");

    AppSettings settings;
    CHECK(settings.powerShell7AskAtStart && settings.powerShell7Path.empty(), "settings: asks at start, and finds it by itself");
    settings.powerShell7AskAtStart = false;
    settings.powerShell7Path = L"D:\\tools\\pwsh\\pwsh.exe";
    const auto back = DeserializeAppSettings(SerializeAppSettings(settings));
    CHECK(!back.powerShell7AskAtStart && back.powerShell7Path == settings.powerShell7Path, "settings: both come back");
}
