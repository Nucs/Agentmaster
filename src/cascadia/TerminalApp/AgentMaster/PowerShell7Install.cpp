// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — installing PowerShell 7 from Microsoft (see PowerShell7Install.h, doc/agentmaster/POWERSHELL7.md §3).
// Plain C++ + Win32 (no WinRT, no PCH): the harness compiles it too.

#include "PowerShell7Install.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h> // CoInitializeEx around ShellExecuteEx
#include <shellapi.h>
#include <softpub.h> // WINTRUST_ACTION_GENERIC_VERIFY_V2
#include <wincrypt.h>
#include <winhttp.h>
#include <wintrust.h>

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException, AgentmasterStateDir, FindPowerShell7
#include "DialogEcho.h" // ShellExecuteWithEcho: Windows' administrator question is echoed like every dialog
#include "Json.h"
#include "Persistence.h" // LoadAppSettings: the PowerShell the user set, for the last look
#include "ProfileBootstrap.h" // Profiles::detail::Utf8ToWide

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace Agentmaster
{
    namespace
    {
        /// <summary>Microsoft's pointer to the current long-term release: a small JSON file, the one its own installers read.</summary>
        constexpr const wchar_t* kPointerUrl = L"https://aka.ms/pwsh-buildinfo-lts";

        /// <summary>The pointer file is ~200 bytes; more than this is not it.</summary>
        constexpr size_t kPointerMaxBytes = 64 * 1024;

        /// <summary>The least time between two progress reports of a download: smooth for the eye, nothing for the UI thread.</summary>
        constexpr uint64_t kProgressEveryMs = 100;

        /// <summary>Writes one line of this unit into hooks.log.</summary>
        /// <param name="text">The line without its tag and line end.</param>
        /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
        void LogInstallStep(const std::wstring& text)
        {
            AppendStateLog(L"hooks.log", L"[pwsh7] " + text + L"\n");
        }

        /// <summary>Windows' own words for an error code, without the trailing line end.</summary>
        /// <param name="code">A Win32 error, a Windows Installer exit code, or a WinHTTP error.</param>
        /// <returns>"error 1603: Fatal error during installation."; "error N" when Windows has no words.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring ErrorWords(uint32_t code)
        {
            wchar_t text[512]{};
            // WinHTTP's messages live in its own module; every other code is the system's.
            const bool web = code >= WINHTTP_ERROR_BASE && code <= WINHTTP_ERROR_LAST;
            DWORD length = ::FormatMessageW((web ? FORMAT_MESSAGE_FROM_HMODULE : FORMAT_MESSAGE_FROM_SYSTEM) | FORMAT_MESSAGE_IGNORE_INSERTS,
                                            web ? ::GetModuleHandleW(L"winhttp.dll") : nullptr,
                                            code,
                                            0,
                                            text,
                                            static_cast<DWORD>(std::size(text)),
                                            nullptr);
            while (length > 0 && (text[length - 1] == L'\n' || text[length - 1] == L'\r' || text[length - 1] == L' '))
            {
                --length;
            }
            return L"error " + std::to_wstring(code) + (length > 0 ? L": " + std::wstring{ text, length } : std::wstring{});
        }

        /// <summary>A download's problem as a sentence for the dialog.</summary>
        /// <param name="error">GetLastError of the WinHTTP call that failed.</param>
        /// <returns>The sentence, with what to do about it.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring DownloadProblem(DWORD error)
        {
            switch (error)
            {
            case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            case ERROR_WINHTTP_CANNOT_CONNECT:
                return L"The download server could not be reached. Check the internet connection, then try again.";
            case ERROR_WINHTTP_TIMEOUT:
            case ERROR_WINHTTP_CONNECTION_ERROR:
                return L"The connection to the download server broke off. Try again.";
            default:
                return L"The download did not work (" + ErrorWords(error) + L"). Try again.";
            }
        }

        /// <summary>Owns a WinHTTP handle for one scope.</summary>
        struct WebHandle
        {
            /// <summary>The handle; null = none.</summary>
            HINTERNET h{ nullptr };
            /// <summary>Takes a handle (null is fine).</summary>
            /// <param name="handle">The handle.</param>
            explicit WebHandle(HINTERNET handle) noexcept :
                h{ handle } {}
            /// <summary>Closes it.</summary>
            ~WebHandle()
            {
                if (h)
                {
                    ::WinHttpCloseHandle(h);
                }
            }
            WebHandle(const WebHandle&) = delete;
            WebHandle& operator=(const WebHandle&) = delete;
        };

        /// <summary>
        /// One https GET at a time, which another thread can end while it waits for the server.
        /// </summary>
        /// <remarks>
        /// WinHTTP's one way to interrupt a synchronous call is closing its request handle, so that handle is shared: whichever side
        /// takes it out of _request under the lock closes it, and the other finds null.
        /// </remarks>
        class WebRequest
        {
        public:
            /// <summary>Fetches a URL and hands its body on, piece by piece. Redirects are followed, never to plain http.</summary>
            /// <param name="url">The address; anything but https is refused.</param>
            /// <param name="size">Gets the body's size before the first piece (0 = the server did not say). Answers false to stop.</param>
            /// <param name="piece">Gets each piece. Answers false to stop.</param>
            /// <returns>"" when the whole body was handed on, "404" when the server has no such file, else a sentence.</returns>
            /// <exception cref="std::bad_alloc">If a buffer cannot be allocated.</exception>
            std::wstring Get(const std::wstring& url, const std::function<bool(uint64_t)>& size, const std::function<bool(const char*, DWORD)>& piece)
            {
                URL_COMPONENTS parts{};
                parts.dwStructSize = sizeof(parts);
                wchar_t host[256]{};
                wchar_t path[2048]{};
                parts.lpszHostName = host;
                parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
                parts.lpszUrlPath = path;
                parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
                if (!::WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS)
                {
                    return L"The download address is not an https one: " + url;
                }
                const WebHandle session{ ::WinHttpOpen(L"Agentmaster/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0) };
                if (!session.h)
                {
                    return DownloadProblem(::GetLastError());
                }
                ::WinHttpSetTimeouts(session.h, 15000, 15000, 30000, 60000); // name, connect, send, each receive
                const WebHandle connection{ ::WinHttpConnect(session.h, host, parts.nPort, 0) };
                const HINTERNET request = connection.h ? ::WinHttpOpenRequest(connection.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
                if (!request)
                {
                    return DownloadProblem(::GetLastError());
                }
                {
                    std::lock_guard lk{ _mtx };
                    _request = request;
                }
                // Declared after the two handles above, so it goes first: a request must be closed before its connection.
                struct CloseAtEnd
                {
                    WebRequest& self;
                    ~CloseAtEnd() { self.Abort(); } // nothing left to close when Abort was the reason for the end
                } const closeAtEnd{ *this };

                // Asked once before the first wait: a stop that came a moment ago found no request to close.
                if (!size(0))
                {
                    return L"The download was stopped.";
                }
                if (!::WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !::WinHttpReceiveResponse(request, nullptr))
                {
                    return DownloadProblem(::GetLastError());
                }
                DWORD status = 0;
                DWORD bytes = sizeof(status);
                ::WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &bytes, WINHTTP_NO_HEADER_INDEX);
                if (status == HTTP_STATUS_NOT_FOUND)
                {
                    return L"404";
                }
                if (status != HTTP_STATUS_OK)
                {
                    return L"The download server answered with HTTP " + std::to_wstring(status) + L". Try again later.";
                }
                uint64_t expected = 0;
                bytes = sizeof(expected);
                if (!::WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64, WINHTTP_HEADER_NAME_BY_INDEX, &expected, &bytes, WINHTTP_NO_HEADER_INDEX))
                {
                    expected = 0; // a body sent in chunks says no size
                }
                if (!size(expected))
                {
                    return L"The download was stopped.";
                }
                std::vector<char> buffer(256 * 1024);
                uint64_t received = 0;
                for (;;)
                {
                    DWORD read = 0;
                    if (!::WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &read))
                    {
                        return DownloadProblem(::GetLastError());
                    }
                    if (read == 0)
                    {
                        break;
                    }
                    received += read;
                    if (!piece(buffer.data(), read))
                    {
                        return L"The download was stopped.";
                    }
                }
                // WinHTTP reports a connection that closed early as an ordinary end.
                return expected != 0 && received != expected ? std::wstring{ L"The connection to the download server broke off. Try again." } : std::wstring{};
            }

            /// <summary>Ends the request that waits now, if any. From any thread; never throws.</summary>
            void Abort() noexcept
            {
                HINTERNET request = nullptr;
                {
                    std::lock_guard lk{ _mtx };
                    std::swap(request, _request);
                }
                if (request)
                {
                    ::WinHttpCloseHandle(request);
                }
            }

        private:
            std::mutex _mtx;
            /// <summary>The request in flight; whoever takes it out closes it.</summary>
            HINTERNET _request{ nullptr };
        };

        /// <summary>Downloads into a file through a WebRequest the caller can abort (DownloadHttpsFile's body).</summary>
        /// <param name="request">The request object.</param>
        /// <param name="url">The address.</param>
        /// <param name="file">The file.</param>
        /// <param name="progress">DownloadHttpsFile's.</param>
        /// <returns>DownloadHttpsFile's.</returns>
        /// <exception cref="std::bad_alloc">If a buffer cannot be allocated.</exception>
        std::wstring DownloadInto(WebRequest& request, const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress)
        {
            // Under another name until the whole body is there: a file with the final name is always a complete one.
            const std::wstring part = file + L".part";
            const HANDLE out = ::CreateFileW(part.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out == INVALID_HANDLE_VALUE)
            {
                return L"The download could not be saved (" + ErrorWords(::GetLastError()) + L"): " + part;
            }
            uint64_t total = 0;
            uint64_t received = 0;
            std::wstring diskProblem;
            std::wstring problem;
            try
            {
                problem = request.Get(
                    url,
                    [&](uint64_t size) {
                        total = size;
                        return progress(0, total);
                    },
                    [&](const char* bytes, DWORD count) {
                        DWORD written = 0;
                        if (!::WriteFile(out, bytes, count, &written, nullptr) || written != count)
                        {
                            diskProblem = L"The download could not be saved (" + ErrorWords(::GetLastError()) + L").";
                            return false;
                        }
                        received += count;
                        return progress(received, total);
                    });
            }
            catch (...)
            {
                ::CloseHandle(out);
                ::DeleteFileW(part.c_str());
                throw;
            }
            ::CloseHandle(out);
            if (!diskProblem.empty())
            {
                problem = diskProblem;
            }
            if (problem.empty() && !::MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                problem = L"The download could not be saved (" + ErrorWords(::GetLastError()) + L"): " + file;
            }
            if (!problem.empty())
            {
                ::DeleteFileW(part.c_str());
            }
            return problem;
        }

        /// <summary>The folder the MSI and the installer's log are kept in: inside the profile, because a packaged Agentmaster's
        /// %TEMP% can be a private copy that msiexec, another program, does not see.</summary>
        /// <returns>&lt;profile&gt;\powershell7.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring InstallFolder()
        {
            return AgentmasterStateDir() + L"\\powershell7";
        }

        /// <summary>The actions' fileFor: makes the folder, clears what an earlier try left (113 MB each), and names the file.</summary>
        /// <param name="version">The version.</param>
        /// <returns>The MSI's full path.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring MsiFileFor(const std::wstring& version)
        {
            namespace fs = std::filesystem;
            const fs::path folder{ InstallFolder() };
            const std::wstring leaf = L"PowerShell-" + version + L"-win-" + PowerShell7MsiArchitecture() + L".msi";
            std::error_code ec;
            fs::create_directories(folder, ec); // a failure shows when the file is opened, with its reason
            for (fs::directory_iterator it{ folder, ec }, end; !ec && it != end; it.increment(ec))
            {
                const auto extension = it->path().extension();
                if (extension == L".msi" || extension == L".part")
                {
                    std::error_code ignored; // one that is still in use goes at the next install
                    fs::remove(it->path(), ignored);
                }
            }
            return (folder / leaf).wstring();
        }

        /// <summary>The actions' run: msiexec with administrator rights, silent.</summary>
        /// <param name="file">The MSI.</param>
        /// <param name="owner">The window the question belongs to.</param>
        /// <param name="approved">Called once the user said Yes.</param>
        /// <returns>How it ended.</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        PowerShell7InstallerRun RunMsiAsAdministrator(const std::wstring& file, void* owner, const std::function<void()>& approved)
        {
            PowerShell7InstallerRun run;
            wchar_t system[MAX_PATH]{};
            const UINT length = ::GetSystemDirectoryW(system, MAX_PATH);
            if (length == 0 || length >= MAX_PATH)
            {
                run.error = ::GetLastError();
                return run;
            }
            const std::wstring msiexec = std::wstring{ system, length } + L"\\msiexec.exe";
            // /qn: no window of its own (the dialog shows the progress). ADD_PATH puts pwsh on every new shell's PATH. The other
            // properties keep Microsoft's defaults, which include updates through Microsoft Update.
            const std::wstring arguments = L"/i \"" + file + L"\" /qn /norestart ADD_PATH=1 /l*v \"" + InstallFolder() + L"\\install.log\"";
            SHELLEXECUTEINFOW start{};
            start.cbSize = sizeof(start);
            start.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
            start.hwnd = static_cast<HWND>(owner);
            start.lpVerb = L"runas";
            start.lpFile = msiexec.c_str();
            start.lpParameters = arguments.c_str();
            start.nShow = SW_HIDE;
            // The shell may elevate through a COM object, so the thread needs an apartment — only for the call: an apartment
            // thread that then waits without pumping messages holds up every broadcast, and the installer sends one for the PATH.
            const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            const BOOL started = DialogEcho::ShellExecuteWithEcho(&start, L"install PowerShell 7 from Microsoft");
            run.error = started ? ERROR_SUCCESS : ::GetLastError();
            if (SUCCEEDED(com))
            {
                ::CoUninitialize();
            }
            if (!started)
            {
                return run;
            }
            run.started = true;
            approved();
            if (start.hProcess)
            {
                DWORD exitCode = 0;
                const bool ended = ::WaitForSingleObject(start.hProcess, kPowerShell7InstallerMaxMs) == WAIT_OBJECT_0 && ::GetExitCodeProcess(start.hProcess, &exitCode);
                run.exitCode = ended ? exitCode : 0xFFFFFFFFu;
                ::CloseHandle(start.hProcess);
            }
            return run;
        }

        /// <summary>The real outside world.</summary>
        /// <returns>The actions of the app's one installer.</returns>
        /// <exception cref="std::bad_alloc">If they cannot be allocated.</exception>
        PowerShell7InstallActions RealActions()
        {
            const auto request = std::make_shared<WebRequest>();
            PowerShell7InstallActions actions;
            actions.latestVersion = [request]() {
                std::string body;
                const auto problem = request->Get(
                    kPointerUrl, [](uint64_t) { return true; }, [&body](const char* bytes, DWORD count) {
                        body.append(bytes, count);
                        return body.size() <= kPointerMaxBytes;
                    });
                const auto version = problem.empty() ? ParsePowerShell7Pointer(Profiles::detail::Utf8ToWide(body)) : std::wstring{};
                if (version.empty())
                {
                    LogInstallStep(L"Microsoft's pointer to the current version gave none" + (problem.empty() ? std::wstring{ L" with an MSI" } : L": " + problem));
                }
                return version;
            };
            actions.fileFor = MsiFileFor;
            actions.download = [request](const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress) {
                return DownloadInto(*request, url, file, progress);
            };
            actions.abortRequest = [request]() { request->Abort(); };
            actions.signatureProblem = MicrosoftSignatureProblem;
            actions.run = RunMsiAsAdministrator;
            actions.findInstalled = []() { return FindPowerShell7(LoadAppSettings().powerShell7Path).exe; };
            actions.discard = [](const std::wstring& file) { ::DeleteFileW(file.c_str()); };
            return actions;
        }

        /// <summary>A byte count as whole megabytes, the way Windows shows them.</summary>
        /// <param name="bytes">The count.</param>
        /// <returns>The number, rounded.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring Megabytes(uint64_t bytes)
        {
            constexpr uint64_t kMegabyte = 1024ull * 1024ull;
            return std::to_wstring((bytes + kMegabyte / 2) / kMegabyte);
        }
    }

    std::wstring ParsePowerShell7Pointer(std::wstring_view text)
    {
        const auto root = json::Parse(text);
        if (!root)
        {
            return {};
        }
        std::wstring tag = root->StrAt(L"ReleaseTag");
        if (!tag.empty() && tag.front() == L'v')
        {
            tag.erase(0, 1);
        }
        // "7.6." and nothing but digits: a preview ("7.6.0-rc.1") is no stable release, and the text becomes part of a URL.
        if (tag.compare(0, kPowerShell7MsiLine.size(), kPowerShell7MsiLine) != 0 || tag.size() == kPowerShell7MsiLine.size() || tag.size() > kPowerShell7MsiLine.size() + 4 ||
            !std::all_of(tag.begin() + static_cast<std::ptrdiff_t>(kPowerShell7MsiLine.size()), tag.end(), [](wchar_t c) { return c >= L'0' && c <= L'9'; }))
        {
            return {};
        }
        return tag;
    }

    std::wstring PowerShell7MsiUrl(std::wstring_view version, std::wstring_view architecture)
    {
        const std::wstring v{ version };
        return L"https://github.com/PowerShell/PowerShell/releases/download/v" + v + L"/PowerShell-" + v + L"-win-" + std::wstring{ architecture } + L".msi";
    }

    std::wstring PowerShell7MsiArchitecture() noexcept
    {
        USHORT process = 0;
        USHORT native = 0;
        if (::IsWow64Process2(::GetCurrentProcess(), &process, &native))
        {
            if (native == IMAGE_FILE_MACHINE_ARM64)
            {
                return L"arm64";
            }
            if (native == IMAGE_FILE_MACHINE_I386)
            {
                return L"x86";
            }
        }
        return L"x64";
    }

    std::wstring PowerShell7RunProblem(const PowerShell7InstallerRun& run)
    {
        if (!run.started)
        {
            switch (run.error)
            {
            case ERROR_CANCELLED:
                return L"Windows' question was declined, so nothing was installed.";
            case ERROR_ACCESS_DISABLED_BY_POLICY:
                return L"This PC's rules don't let your account install programs.";
            default:
                return L"Windows could not start its installer (" + ErrorWords(run.error) + L").";
            }
        }
        switch (run.exitCode)
        {
        case ERROR_SUCCESS:
        case ERROR_SUCCESS_REBOOT_REQUIRED: // 3010: a file in use is replaced at the next restart; pwsh.exe runs already
        case ERROR_SUCCESS_REBOOT_INITIATED:
            return {};
        case ERROR_INSTALL_USEREXIT:
            return L"The installation was cancelled.";
        case ERROR_INSTALL_ALREADY_RUNNING:
            return L"Another installation is running on this PC. Try again when it has finished.";
        case ERROR_INSTALL_PACKAGE_REJECTED:
        case ERROR_INSTALL_REMOTE_DISALLOWED:
            return L"This PC's rules don't let your account install programs.";
        case 0xFFFFFFFFu:
            return L"Windows Installer hasn't finished after 20 minutes. If it finishes later, sessions can start then.";
        default:
            return L"Windows Installer could not install it (" + ErrorWords(run.exitCode) + L"). Its log: " + InstallFolder() + L"\\install.log";
        }
    }

    std::wstring PowerShell7ProgressText(const PowerShell7InstallState& state)
    {
        const std::wstring name = state.version.empty() ? std::wstring{ L"PowerShell 7" } : L"PowerShell " + state.version;
        switch (state.step)
        {
        case PowerShell7InstallStep::LookingUp:
            return L"Asking Microsoft for the current version\x2026";
        case PowerShell7InstallStep::Downloading:
            if (state.receivedBytes == 0 && state.totalBytes == 0)
            {
                return L"Downloading " + name + L"\x2026"; // the server has not answered yet
            }
            return L"Downloading " + name + L": " + Megabytes(state.receivedBytes) + (state.totalBytes != 0 ? L" of " + Megabytes(state.totalBytes) : std::wstring{}) + L" MB";
        case PowerShell7InstallStep::Checking:
            return L"Checking Microsoft's signature\x2026";
        case PowerShell7InstallStep::Approval:
            return L"Windows asks for your approval. If you don't see its question, look for a flashing shield in the taskbar.";
        case PowerShell7InstallStep::Installing:
            return L"Installing " + name + L"\x2026 This takes about half a minute.";
        case PowerShell7InstallStep::Done:
            return name + L" is installed.";
        case PowerShell7InstallStep::Failed:
            return state.problem;
        case PowerShell7InstallStep::Idle:
        default:
            return {};
        }
    }

    double PowerShell7ProgressPercent(const PowerShell7InstallState& state) noexcept
    {
        if (state.step != PowerShell7InstallStep::Downloading || state.totalBytes == 0)
        {
            return -1.0;
        }
        return std::min(100.0, static_cast<double>(state.receivedBytes) * 100.0 / static_cast<double>(state.totalBytes));
    }

    std::wstring MicrosoftSignatureProblem(const std::wstring& file, std::shared_ptr<void>& pin)
    {
        // Sharing READ alone: from here on nobody can write, replace, rename or delete the file, and the elevated installer reads
        // exactly the bytes that are checked below.
        const HANDLE handle = ::CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
        {
            return L"The downloaded file could not be opened (" + ErrorWords(::GetLastError()) + L").";
        }
        pin = std::shared_ptr<void>{ handle, [](void* h) { ::CloseHandle(h); } };

        WINTRUST_FILE_INFO info{};
        info.cbStruct = sizeof(info);
        info.pcwszFilePath = file.c_str();
        info.hFile = handle;
        WINTRUST_DATA data{};
        data.cbStruct = sizeof(data);
        data.dwUIChoice = WTD_UI_NONE;
        data.fdwRevocationChecks = WTD_REVOKE_NONE; // a proxy that hides the revocation servers would fail every install
        data.dwUnionChoice = WTD_CHOICE_FILE;
        data.pFile = &info;
        data.dwStateAction = WTD_STATEACTION_VERIFY;
        data.dwProvFlags = WTD_DISABLE_MD2_MD4;
        GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
        const LONG trusted = ::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);

        std::wstring problem;
        if (trusted != ERROR_SUCCESS)
        {
            problem = L"Windows does not trust the downloaded file's signature (" + ErrorWords(static_cast<uint32_t>(trusted)) + L").";
        }
        else
        {
            // Trusted only means that SOME known publisher signed it. The publisher is read from the state the check left.
            auto* const provider = ::WTHelperProvDataFromStateData(data.hWVTStateData);
            auto* const signer = provider ? ::WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
            const CERT_CONTEXT* const certificate = signer && signer->csCertChain > 0 ? signer->pasCertChain[0].pCert : nullptr;
            wchar_t organization[256]{};
            if (certificate)
            {
                ::CertGetNameStringW(certificate, CERT_NAME_ATTR_TYPE, 0, const_cast<char*>(szOID_ORGANIZATION_NAME), organization, static_cast<DWORD>(std::size(organization)));
            }
            bool microsoftRoot = false;
            if (signer && signer->pChainContext)
            {
                // Two questions, because Microsoft signs under two families of roots and each has a check of its own.
                for (const DWORD flags : { DWORD{ 0 }, DWORD{ MICROSOFT_ROOT_CERT_CHAIN_POLICY_CHECK_APPLICATION_ROOT_FLAG } })
                {
                    CERT_CHAIN_POLICY_PARA parameters{};
                    parameters.cbSize = sizeof(parameters);
                    parameters.dwFlags = flags;
                    CERT_CHAIN_POLICY_STATUS status{};
                    status.cbSize = sizeof(status);
                    microsoftRoot = microsoftRoot || (::CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_MICROSOFT_ROOT, signer->pChainContext, &parameters, &status) && status.dwError == ERROR_SUCCESS);
                }
            }
            if (std::wstring_view{ organization } != L"Microsoft Corporation" || !microsoftRoot)
            {
                problem = L"The downloaded file is signed by " + (organization[0] == L'\0' ? std::wstring{ L"an unknown publisher" } : L"\x201C" + std::wstring{ organization } + L"\x201D") + L", not by Microsoft.";
            }
        }
        data.dwStateAction = WTD_STATEACTION_CLOSE; // frees what the check kept, whatever it said
        ::WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
        if (!problem.empty())
        {
            pin.reset(); // nothing to protect, and the caller deletes the file
        }
        return problem;
    }

    std::wstring DownloadHttpsFile(const std::wstring& url, const std::wstring& file, const std::function<bool(uint64_t, uint64_t)>& progress)
    {
        WebRequest request;
        return DownloadInto(request, url, file, progress);
    }

    PowerShell7Installer::PowerShell7Installer(PowerShell7InstallActions actions) :
        _actions{ std::move(actions) }
    {
    }

    PowerShell7Installer::~PowerShell7Installer()
    {
        Cancel();
        if (_worker.joinable())
        {
            _worker.join();
        }
        if (!_keptFile.empty())
        {
            _actions.discard(_keptFile);
        }
    }

    bool PowerShell7Installer::Start(void* ownerWindow) noexcept
    {
        try
        {
            std::thread finished;
            {
                std::lock_guard lk{ _mtx };
                if (_state.Running())
                {
                    return false; // the other window's click started it: both watch the same run
                }
                finished = std::move(_worker);
                _cancel.store(false);
                _state = PowerShell7InstallState{};
                _state.step = PowerShell7InstallStep::LookingUp; // from here on every other Start leaves above
            }
            if (finished.joinable())
            {
                finished.join(); // outside the lock: its last act is to tell the listeners, which takes the lock
            }
            std::thread worker{ [this, ownerWindow]() noexcept {
                try
                {
                    _Run(ownerWindow);
                }
                catch (...)
                {
                    // Rule #18, and the thread's terminate-net. Recovery: the dialog says so and offers another try.
                    LogSwallowedException(L"PowerShell7Installer::_Run");
                    _FailUnexpectedly();
                }
            } };
            {
                std::lock_guard lk{ _mtx };
                _worker = std::move(worker);
            }
            _Notify();
            return true;
        }
        catch (...)
        {
            // Rule #18. No thread could be made: the state must not stay "running", or every later click would do nothing.
            LogSwallowedException(L"PowerShell7Installer::Start");
            _FailUnexpectedly();
            return false;
        }
    }

    void PowerShell7Installer::_FailUnexpectedly() noexcept
    {
        try
        {
            _Set([](PowerShell7InstallState& s) {
                s.step = PowerShell7InstallStep::Failed; // first: it cannot throw, and it is what lets the user try again
                s.problem = L"The installation stopped because of an unexpected error. Try again.";
            });
        }
        catch (...)
        {
            LogSwallowedException(L"PowerShell7Installer::_FailUnexpectedly"); // recovery: Failed without words
        }
    }

    void PowerShell7Installer::Cancel() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                if (_state.step != PowerShell7InstallStep::LookingUp && _state.step != PowerShell7InstallStep::Downloading)
                {
                    return;
                }
                _cancel.store(true); // before the abort: a request made in between looks at it before it waits
            }
            _actions.abortRequest();
        }
        catch (...)
        {
            LogSwallowedException(L"PowerShell7Installer::Cancel"); // recovery: the flag is set, the download stops at its next piece
        }
    }

    void PowerShell7Installer::Forget() noexcept
    {
        try
        {
            std::wstring file;
            {
                std::lock_guard lk{ _mtx };
                if (_state.Running())
                {
                    return;
                }
                _state = PowerShell7InstallState{};
                file.swap(_keptFile);
                _keptVersion.clear();
            }
            if (!file.empty())
            {
                _actions.discard(file);
            }
            _Notify();
        }
        catch (...)
        {
            LogSwallowedException(L"PowerShell7Installer::Forget"); // recovery: the file goes at the next install (MsiFileFor)
        }
    }

    PowerShell7InstallState PowerShell7Installer::State() const
    {
        std::lock_guard lk{ _mtx };
        return _state;
    }

    uint64_t PowerShell7Installer::AddListener(std::function<void()> changed)
    {
        std::lock_guard lk{ _mtx };
        _listeners.emplace_back(_nextListener, std::move(changed));
        return _nextListener++;
    }

    void PowerShell7Installer::RemoveListener(uint64_t token) noexcept
    {
        std::lock_guard lk{ _mtx };
        std::erase_if(_listeners, [token](const auto& entry) { return entry.first == token; });
    }

    void PowerShell7Installer::_Set(const std::function<void(PowerShell7InstallState&)>& change)
    {
        {
            std::lock_guard lk{ _mtx };
            change(_state);
        }
        _Notify();
    }

    void PowerShell7Installer::_Notify() noexcept
    {
        try
        {
            std::vector<std::function<void()>> listeners;
            {
                std::lock_guard lk{ _mtx };
                listeners.reserve(_listeners.size());
                for (const auto& [token, listener] : _listeners)
                {
                    listeners.push_back(listener);
                }
            }
            for (const auto& listener : listeners)
            {
                try
                {
                    listener();
                }
                catch (...)
                {
                    LogSwallowedException(L"PowerShell7Installer listener"); // recovery: the others still hear it
                }
            }
        }
        catch (...)
        {
            LogSwallowedException(L"PowerShell7Installer::_Notify"); // recovery: the next change tells them
        }
    }

    std::wstring PowerShell7Installer::_Download(std::wstring& version, std::wstring& file)
    {
        for (;;)
        {
            file = _actions.fileFor(version);
            const std::wstring url = PowerShell7MsiUrl(version, PowerShell7MsiArchitecture());
            LogInstallStep(L"downloading " + url);
            _Set([&version](PowerShell7InstallState& s) {
                s.step = PowerShell7InstallStep::Downloading;
                s.version = version;
                s.receivedBytes = 0;
                s.totalBytes = 0;
            });
            const uint64_t begun = ::GetTickCount64();
            uint64_t lastReport = 0;
            const std::wstring problem = _actions.download(url, file, [&](uint64_t received, uint64_t total) {
                if (_cancel.load())
                {
                    return false;
                }
                const uint64_t now = ::GetTickCount64();
                if (now - lastReport >= kProgressEveryMs || received == total)
                {
                    lastReport = now;
                    _Set([received, total](PowerShell7InstallState& s) {
                        s.receivedBytes = received;
                        s.totalBytes = total;
                    });
                }
                return true;
            });
            if (problem.empty())
            {
                LogInstallStep(L"downloaded " + Megabytes(State().receivedBytes) + L" MB in " + std::to_wstring((::GetTickCount64() - begun) / 1000) + L" s");
                return {};
            }
            if (problem == L"404" && version != kPowerShell7PinnedVersion && !_cancel.load())
            {
                LogInstallStep(L"PowerShell " + version + L" has no MSI; taking " + std::wstring{ kPowerShell7PinnedVersion });
                version = kPowerShell7PinnedVersion;
                continue;
            }
            return problem == L"404" ? L"Microsoft's server has no installer for PowerShell " + version + L"." : problem;
        }
    }

    void PowerShell7Installer::_Run(void* ownerWindow)
    {
        // The two ways out before Windows is asked.
        const auto fail = [this](const std::wstring& problem) {
            LogInstallStep(L"install failed: " + problem);
            _Set([&problem](PowerShell7InstallState& s) {
                s.step = PowerShell7InstallStep::Failed;
                s.problem = problem;
            });
        };
        const auto stop = [this]() {
            LogInstallStep(L"install cancelled by the user");
            _Set([](PowerShell7InstallState& s) { s = PowerShell7InstallState{}; });
        };

        std::wstring version;
        std::wstring file;
        {
            std::lock_guard lk{ _mtx };
            version = _keptVersion; // a download the user already waited for, whose install was declined
            file = _keptFile;
        }
        if (file.empty())
        {
            version = _actions.latestVersion();
            if (_cancel.load())
            {
                stop();
                return;
            }
            if (version.empty())
            {
                version = kPowerShell7PinnedVersion;
            }
            if (const std::wstring problem = _Download(version, file); _cancel.load())
            {
                if (problem.empty())
                {
                    _actions.discard(file); // the last piece arrived together with the cancel
                }
                stop();
                return;
            }
            else if (!problem.empty())
            {
                fail(problem);
                return;
            }
        }

        _Set([&version](PowerShell7InstallState& s) {
            s.step = PowerShell7InstallStep::Checking;
            s.version = version;
        });
        std::shared_ptr<void> pin; // held until msiexec is done with the file
        const std::wstring signature = _actions.signatureProblem(file, pin);
        const auto dropFile = [&]() {
            pin.reset();
            {
                std::lock_guard lk{ _mtx };
                _keptFile.clear();
                _keptVersion.clear();
            }
            _actions.discard(file);
        };
        if (!signature.empty())
        {
            dropFile();
            fail(signature + L" Nothing was installed.");
            return;
        }
        LogInstallStep(L"the signature is Microsoft's; asking Windows for administrator rights");
        {
            std::lock_guard lk{ _mtx };
            _keptFile = file;
            _keptVersion = version;
        }

        _Set([](PowerShell7InstallState& s) { s.step = PowerShell7InstallStep::Approval; });
        const uint64_t begun = ::GetTickCount64();
        const PowerShell7InstallerRun run = _actions.run(file, ownerWindow, [this]() {
            _Set([](PowerShell7InstallState& s) { s.step = PowerShell7InstallStep::Installing; });
        });
        const std::wstring problem = PowerShell7RunProblem(run);
        LogInstallStep(run.started ? L"msiexec ended with " + std::to_wstring(run.exitCode) + L" after " + std::to_wstring((::GetTickCount64() - begun) / 1000) + L" s" :
                                     L"msiexec did not start (error " + std::to_wstring(run.error) + L")");
        if (!run.started && run.error == ERROR_CANCELLED)
        {
            pin.reset(); // the file stays for the next try, which checks it again
            fail(problem);
            return;
        }
        dropFile();
        if (!problem.empty())
        {
            fail(problem);
            return;
        }
        const std::wstring exe = _actions.findInstalled();
        if (exe.empty())
        {
            fail(L"Windows Installer reported success, but no PowerShell 7 was found on this PC afterwards.");
            return;
        }
        LogInstallStep(L"PowerShell " + version + L" is installed: " + exe);
        _Set([&exe](PowerShell7InstallState& s) {
            s.step = PowerShell7InstallStep::Done;
            s.exe = exe;
        });
    }

    PowerShell7Installer& SharedPowerShell7Installer()
    {
        // Leaked on purpose: its worker may sit in Windows' question when the app ends, and a static's destructor would wait for it.
        static PowerShell7Installer* const installer = new PowerShell7Installer{ RealActions() };
        return *installer;
    }
}
