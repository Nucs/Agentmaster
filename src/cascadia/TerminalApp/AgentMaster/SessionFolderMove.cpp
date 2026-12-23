// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE MISSING-FOLDER GATE's engine half. The contract is SessionFolderMove.h; the design and the user's picks
// are FOLDER_GATE.md.
//
// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing), and no other engine TU: the harness
// compiles it on its own (tests_folder_move.cpp). Every Win32 path goes through ExtendedPath (\\?\), because a transcript's
// tool-result files under a long project name pass MAX_PATH.

#include "SessionFolderMove.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <memory>

#pragma comment(lib, "bcrypt.lib") // BCryptOpenAlgorithmProvider / BCryptHashData: HashFileSha256's streaming SHA-256

namespace Agentmaster
{
    // Rule #18's chokepoint (ClaudeSpawn.cpp), declared here as FolderProbe.h declares it: this TU stays free of ClaudeSpawn.h,
    // and every program that links it links ClaudeSpawn.cpp too (the isolated test runner defines a stand-in).
    void LogSwallowedException(const wchar_t* context) noexcept;

    namespace
    {
        /// <summary>The longest project folder name Claude Code writes before it cuts the name and adds the hash.</summary>
        constexpr size_t kClaudeProjectNameLimit = 200;

        /// <summary>The block HashFileSha256 reads at a time.</summary>
        constexpr DWORD kHashBlockBytes = 1u << 20;

        /// <summary>
        /// The \\?\ form of an absolute path, so every Win32 call here passes MAX_PATH; '/' becomes '\' first (\\?\ turns off
        /// Windows' own normalization). A relative or already-extended path is returned as it is (normalized slashes).
        /// </summary>
        /// <param name="path">A path.</param>
        /// <returns>The extended form.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring ExtendedPath(const std::wstring& path)
        {
            std::wstring p = path;
            std::replace(p.begin(), p.end(), L'/', L'\\');
            if (p.rfind(L"\\\\?\\", 0) == 0)
            {
                return p;
            }
            if (p.rfind(L"\\\\", 0) == 0)
            {
                return L"\\\\?\\UNC\\" + p.substr(2); // \\server\share\x -> \\?\UNC\server\share\x
            }
            if (p.size() >= 3 && p[1] == L':' && p[2] == L'\\')
            {
                return L"\\\\?\\" + p;
            }
            return p;
        }

        /// <summary>A Win32 error in words with its number ("Access is denied (error 5)"), for the dialog and the logs.</summary>
        /// <param name="error">GetLastError()'s value.</param>
        /// <returns>The text; "error N" alone when Windows has no message for it.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring Win32ErrorText(DWORD error)
        {
            wchar_t* buffer = nullptr;
            const DWORD length = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                                  nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
            std::wstring text;
            if (length > 0 && buffer)
            {
                text.assign(buffer, length);
            }
            if (buffer)
            {
                ::LocalFree(buffer);
            }
            // FormatMessage ends with ".\r\n": the caller's sentence goes on after the error, so both go.
            while (!text.empty() && (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ' || text.back() == L'.'))
            {
                text.pop_back();
            }
            return text.empty() ? (L"error " + std::to_wstring(error)) : (text + L" (error " + std::to_wstring(error) + L")");
        }

        /// <summary>A path with '/' as '\' and its trailing separators dropped, except the one a drive root ("C:\") needs.</summary>
        /// <param name="path">A path.</param>
        /// <returns>The normalized spelling.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring NormalizedFolder(const std::wstring& path)
        {
            std::wstring p = path;
            std::replace(p.begin(), p.end(), L'/', L'\\');
            while (p.size() > 1 && p.back() == L'\\' && !(p.size() == 3 && p[1] == L':'))
            {
                p.pop_back();
            }
            return p;
        }

        /// <summary>One path joined under another with exactly one separator between them.</summary>
        std::wstring JoinPath(const std::wstring& folder, const std::wstring& name)
        {
            if (folder.empty())
            {
                return name;
            }
            return (folder.back() == L'\\' || folder.back() == L'/') ? (folder + name) : (folder + L"\\" + name);
        }

        /// <summary>The last component of a path ("K--source-KvNode" of "...\projects\K--source-KvNode").</summary>
        std::wstring LeafName(const std::wstring& path)
        {
            const std::wstring p = NormalizedFolder(path);
            const auto cut = p.find_last_of(L'\\');
            return cut == std::wstring::npos ? p : p.substr(cut + 1);
        }

        /// <summary>The folder that holds a path ("" for a root or a bare name).</summary>
        std::wstring ParentOf(const std::wstring& path)
        {
            const std::wstring p = NormalizedFolder(path);
            const auto cut = p.find_last_of(L'\\');
            if (cut == std::wstring::npos)
            {
                return {};
            }
            if (cut == 2 && p.size() > 1 && p[1] == L':')
            {
                return p.substr(0, 3); // K:\x -> K:\ (the root keeps its separator)
            }
            return p.substr(0, cut);
        }

        /// <summary>GetFileAttributesW through \\?\ (INVALID_FILE_ATTRIBUTES when nothing is there or it cannot be read).</summary>
        DWORD AttributesOf(const std::wstring& path)
        {
            return ::GetFileAttributesW(ExtendedPath(path).c_str());
        }

        /// <summary>True when the path names an existing directory.</summary>
        bool IsDirectory(const std::wstring& path)
        {
            const DWORD attributes = AttributesOf(path);
            return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        }

        /// <summary>True when anything (a file or a directory) has the path's name.</summary>
        bool Exists(const std::wstring& path)
        {
            return AttributesOf(path) != INVALID_FILE_ATTRIBUTES;
        }

        /// <summary>One entry of a folder tree, relative to its root.</summary>
        struct TreeEntry
        {
            std::wstring relative; // "a\b.txt" under the root
            bool directory{ false };
            bool link{ false }; // a junction or symbolic link (a reparse point): never followed, never copied
            uint64_t bytes{ 0 };
        };

        /// <summary>
        /// Lists a folder tree depth-first, every directory before its children (the order a copy creates them in). A reparse
        /// point is listed as a link and not entered.
        /// </summary>
        /// <param name="root">The tree's root folder.</param>
        /// <param name="relative">The part of the path below the root being listed ("" for the root itself).</param>
        /// <param name="out">Receives the entries.</param>
        /// <param name="error">Receives what failed.</param>
        /// <returns>True when the whole tree was listed.</returns>
        /// <exception cref="std::bad_alloc">If an entry cannot be allocated.</exception>
        bool ListTree(const std::wstring& root, const std::wstring& relative, std::vector<TreeEntry>& out, std::wstring& error)
        {
            const std::wstring folder = relative.empty() ? root : JoinPath(root, relative);
            WIN32_FIND_DATAW data{};
            HANDLE find = ::FindFirstFileExW(ExtendedPath(JoinPath(folder, L"*")).c_str(), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (find == INVALID_HANDLE_VALUE)
            {
                const DWORD e = ::GetLastError();
                if (e == ERROR_FILE_NOT_FOUND)
                {
                    return true; // an empty folder (no "." under \\?\ on some filesystems)
                }
                error = L"could not list " + folder + L": " + Win32ErrorText(e);
                return false;
            }
            bool ok = true;
            do
            {
                const std::wstring name = data.cFileName;
                if (name == L"." || name == L"..")
                {
                    continue;
                }
                TreeEntry entry;
                entry.relative = relative.empty() ? name : JoinPath(relative, name);
                entry.directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                entry.link = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
                entry.bytes = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
                out.push_back(entry);
                if (entry.directory && !entry.link && !ListTree(root, entry.relative, out, error))
                {
                    ok = false;
                    break;
                }
            } while (::FindNextFileW(find, &data));
            ::FindClose(find);
            return ok;
        }

        /// <summary>
        /// Copies one file and proves the copy: CopyFileExW (never over an existing file), then the copy's SHA-256 must be the
        /// source's. The source's digest is computed first unless the caller already has it (the transcript is copied twice).
        /// </summary>
        /// <param name="source">The original.</param>
        /// <param name="destination">The copy's path (nothing may be there).</param>
        /// <param name="sourceHex">In: the source's digest when known ("" = hash it here). Out: the source's digest.</param>
        /// <param name="error">Receives what failed.</param>
        /// <returns>True when the copy exists and matches.</returns>
        /// <exception cref="std::bad_alloc">If a path or a text cannot be allocated.</exception>
        bool CopyFileVerified(const std::wstring& source, const std::wstring& destination, std::wstring& sourceHex, std::wstring& error)
        {
            uint64_t bytes = 0;
            if (sourceHex.empty() && !HashFileSha256(source, sourceHex, bytes))
            {
                error = L"could not read " + source;
                return false;
            }
            if (!::CopyFileExW(ExtendedPath(source).c_str(), ExtendedPath(destination).c_str(), nullptr, nullptr, nullptr, COPY_FILE_FAIL_IF_EXISTS))
            {
                error = L"could not copy " + source + L" to " + destination + L": " + Win32ErrorText(::GetLastError());
                return false;
            }
            std::wstring copyHex;
            if (!HashFileSha256(destination, copyHex, bytes))
            {
                error = L"could not read the copy " + destination;
                return false;
            }
            if (copyHex != sourceHex)
            {
                // A source that changed between its hash and the copy, or a bad write: the copy is not the original.
                error = L"the copy " + destination + L" differs from " + source + L" (SHA-256 " + copyHex.substr(0, 12) + L"\x2026 vs " + sourceHex.substr(0, 12) + L"\x2026)";
                return false;
            }
            return true;
        }

        /// <summary>
        /// Copies a listed tree into a NEW folder, each file verified by SHA-256 (CopyFileVerified). The destination folder must
        /// not exist: it is created here, so a rollback removes exactly what this made.
        /// </summary>
        /// <param name="sourceRoot">The tree's root.</param>
        /// <param name="entries">ListTree's entries of the tree (no links: the plan refuses those).</param>
        /// <param name="destinationRoot">The new folder.</param>
        /// <param name="error">Receives what failed.</param>
        /// <returns>True when every directory and file was made and every file matches.</returns>
        /// <exception cref="std::bad_alloc">If a path or a text cannot be allocated.</exception>
        bool CopyTreeVerified(const std::wstring& sourceRoot, const std::vector<TreeEntry>& entries, const std::wstring& destinationRoot, std::wstring& error)
        {
            if (!::CreateDirectoryW(ExtendedPath(destinationRoot).c_str(), nullptr))
            {
                error = L"could not create " + destinationRoot + L": " + Win32ErrorText(::GetLastError());
                return false;
            }
            for (const auto& entry : entries)
            {
                const std::wstring to = JoinPath(destinationRoot, entry.relative);
                if (entry.directory)
                {
                    if (!::CreateDirectoryW(ExtendedPath(to).c_str(), nullptr))
                    {
                        error = L"could not create " + to + L": " + Win32ErrorText(::GetLastError());
                        return false;
                    }
                    continue;
                }
                std::wstring hex;
                if (!CopyFileVerified(JoinPath(sourceRoot, entry.relative), to, hex, error))
                {
                    return false;
                }
            }
            return true;
        }

        /// <summary>
        /// Removes a folder tree: its files first, then its directories from the deepest up. Read-only files are made
        /// writable first (Claude Code writes none, but a copied tree may hold one).
        /// </summary>
        /// <param name="root">The folder to remove.</param>
        /// <param name="leftovers">Receives each path that could not be removed (null = do not collect).</param>
        /// <returns>True when the whole tree is gone (or was never there).</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        bool RemoveTree(const std::wstring& root, std::vector<std::wstring>* leftovers)
        {
            if (!Exists(root))
            {
                return true;
            }
            std::vector<TreeEntry> entries;
            std::wstring error;
            bool all = ListTree(root, {}, entries, error);
            if (!all && leftovers)
            {
                leftovers->push_back(root + L" (" + error + L")");
            }
            // Files (and links: a link is removed as itself, never followed) first, then directories deepest-first.
            for (const auto& entry : entries)
            {
                if (entry.directory && !entry.link)
                {
                    continue;
                }
                const std::wstring path = ExtendedPath(JoinPath(root, entry.relative));
                const DWORD attributes = ::GetFileAttributesW(path.c_str());
                if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
                {
                    ::SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
                }
                const bool removed = entry.directory ? ::RemoveDirectoryW(path.c_str()) : ::DeleteFileW(path.c_str());
                if (!removed)
                {
                    all = false;
                    if (leftovers)
                    {
                        leftovers->push_back(JoinPath(root, entry.relative));
                    }
                }
            }
            for (auto it = entries.rbegin(); it != entries.rend(); ++it)
            {
                if (it->directory && !it->link && !::RemoveDirectoryW(ExtendedPath(JoinPath(root, it->relative)).c_str()))
                {
                    all = false; // its files' failures were collected above; the folder itself is not repeated
                }
            }
            if (!::RemoveDirectoryW(ExtendedPath(root).c_str()))
            {
                all = false;
                if (leftovers && entries.empty())
                {
                    leftovers->push_back(root);
                }
            }
            return all;
        }

        /// <summary>
        /// Creates a folder and every missing folder above it (CreateDirectoryW per level, through \\?\).
        /// </summary>
        /// <param name="folder">The folder to make.</param>
        /// <param name="error">Receives what failed.</param>
        /// <returns>True when the folder exists afterwards.</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        bool CreateFolderTree(const std::wstring& folder, std::wstring& error)
        {
            if (IsDirectory(folder))
            {
                return true;
            }
            const std::wstring parent = ParentOf(folder);
            if (!parent.empty() && !(parent == NormalizedFolder(folder)) && !CreateFolderTree(parent, error))
            {
                return false;
            }
            if (!::CreateDirectoryW(ExtendedPath(folder).c_str(), nullptr) && ::GetLastError() != ERROR_ALREADY_EXISTS)
            {
                error = L"could not create " + folder + L": " + Win32ErrorText(::GetLastError());
                return false;
            }
            return true;
        }

        /// <summary>Writes a small text file as UTF-8 with a byte-order mark (Notepad reads it right), replacing it.</summary>
        /// <param name="path">The file.</param>
        /// <param name="text">The text.</param>
        /// <returns>True when every byte was written.</returns>
        /// <exception cref="std::bad_alloc">If the UTF-8 buffer cannot be allocated.</exception>
        bool WriteTextFile(const std::wstring& path, const std::wstring& text)
        {
            const int needed = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
            std::string utf8 = "\xEF\xBB\xBF";
            const size_t head = utf8.size();
            utf8.resize(head + static_cast<size_t>((std::max)(needed, 0))); // (std::max): windows.h's max macro
            if (needed > 0)
            {
                ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data() + head, needed, nullptr, nullptr);
            }
            HANDLE file = ::CreateFileW(ExtendedPath(path).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            DWORD written = 0;
            const bool ok = ::WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr) && written == utf8.size();
            ::CloseHandle(file);
            return ok;
        }

        /// <summary>The local time as "yyyy-MM-dd HH-mm-ss": the backup folders' sortable stamp, as the other backups use.</summary>
        std::wstring LocalStamp()
        {
            SYSTEMTIME now{};
            ::GetLocalTime(&now);
            wchar_t text[32]{};
            std::swprintf(text, std::size(text), L"%04u-%02u-%02u %02u-%02u-%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
            return text;
        }

        /// <summary>
        /// The transaction behind MoveSessionFolder: each step records what it made, so Rollback removes exactly that and
        /// nothing else. Before RemoveOriginal succeeds every change is a COPY (the originals untouched), which is what makes the
        /// rollback complete; after it, nothing is undone (the session's files are in their new place and the backup).
        /// </summary>
        class MoveTransaction
        {
        public:
            /// <summary>Binds the transaction to its request, plan and result.</summary>
            /// <param name="request">The move asked for.</param>
            /// <param name="plan">Its plan (ok).</param>
            /// <param name="result">The result being filled.</param>
            MoveTransaction(const SessionFolderMoveRequest& request, const SessionFolderMovePlan& plan, SessionFolderMoveResult& result) :
                _request{ request }, _plan{ plan }, _result{ result }
            {
            }

            /// <summary>Runs every step; on a failure before the point of no return, rolls back.</summary>
            /// <returns>True when the move is done.</returns>
            /// <exception cref="std::bad_alloc">If a path or a text cannot be allocated (MoveSessionFolder catches it and rolls
            /// back).</exception>
            bool Run()
            {
                _id = _request.sessionId;
                _id8 = _id.empty() ? std::wstring{ L"session" } : _id.substr(0, (std::min)(size_t{ 8 }, _id.size())); // (std::min): windows.h's macro
                _stamp = _request.stamp.empty() ? LocalStamp() : _request.stamp;
                // The temporary names: a leading dot and a tail Claude Code never writes, so neither Claude Code's listing
                // nor Agentmaster's transcript lookup (<id>.jsonl exactly) can take a half-made copy for the session.
                _token = _stamp;
                std::replace(_token.begin(), _token.end(), L' ', L'_');
                _token += L"-" + std::to_wstring(::GetCurrentProcessId());
                const bool movesFiles = _plan.transcriptMoves;
                const bool copiesMemory = _plan.memoryCopies;
                if (!movesFiles && !copiesMemory)
                {
                    _result.steps.push_back(L"nothing to move or copy: only the session's folder changes");
                    _result.ok = true;
                    return true;
                }
                if (!_Prepare(movesFiles, copiesMemory) || !_Commit(movesFiles, copiesMemory))
                {
                    if (!_committed)
                    {
                        _Rollback();
                    }
                    // A failure after the point of no return still leaves the move done (its leftovers are named).
                    _result.ok = _committed;
                    return _committed;
                }
                _result.ok = true;
                return true;
            }

            /// <summary>Puts everything back after an exception (MoveSessionFolder's catch): the same rollback.</summary>
            void RollbackAfterException() noexcept
            {
                try
                {
                    if (!_committed)
                    {
                        _Rollback();
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: an allocation failure inside the rollback itself — what it could not reach stays, and
                    // the result says so.
                    LogSwallowedException(L"MoveSessionFolder (the rollback after an exception)");
                    _result.rollbackIncomplete = true;
                }
            }

        private:
            const SessionFolderMoveRequest& _request;
            const SessionFolderMovePlan& _plan;
            SessionFolderMoveResult& _result;
            std::wstring _id, _id8, _stamp, _token;
            std::wstring _sourceHex; // the original transcript's SHA-256 at its first read
            std::wstring _backupFolder; // made by step 1 (removed by a rollback)
            bool _targetProjectCreated{ false }; // step 3 made the new project folder (removed by a rollback when empty)
            bool _memoryParentCreated{ false }; // step 4 made the memory's project folder
            std::wstring _tempTranscript, _tempSidecar, _tempMemory; // the copies under temporary names (steps 3, 4)
            std::wstring _placedTranscript, _placedSidecar; // steps 6, 7 renamed the copies here
            bool _memoryPlaced{ false }; // step 8 renamed the memory copy into place
            bool _emptyMemoryRemoved{ false }; // step 8 removed an EMPTY memory folder to put the copy in its place
            bool _committed{ false }; // step 9 removed the original transcript: no rollback from here on

            /// <summary>True when the test asked this step to fail (SessionFolderMoveRequest::failAtStep).</summary>
            bool _Injected(SessionFolderMoveStep step) const noexcept
            {
                return _request.failAtStep == static_cast<int>(step);
            }

            /// <summary>Records a failure; always false, so a step can return it.</summary>
            bool _Fail(const std::wstring& what)
            {
                _result.error = what;
                return false;
            }

            /// <summary>Steps 1-4: every copy made under a name nobody reads, and proven. Nothing a session uses changes.</summary>
            bool _Prepare(bool movesFiles, bool copiesMemory)
            {
                if (movesFiles)
                {
                    // 1. The backup's own folder, with a README saying a move is under way (left only if the process dies here).
                    if (_Injected(SessionFolderMoveStep::BackupFolder))
                    {
                        return _Fail(L"(test) the backup folder step failed");
                    }
                    std::wstring error;
                    if (!CreateFolderTree(_request.backupRoot, error))
                    {
                        return _Fail(error);
                    }
                    std::wstring candidate = JoinPath(_request.backupRoot, _stamp + L" folder move " + _id8);
                    for (int n = 2; Exists(candidate) && n < 100; ++n)
                    {
                        candidate = JoinPath(_request.backupRoot, _stamp + L" folder move " + _id8 + L" (" + std::to_wstring(n) + L")");
                    }
                    if (!::CreateDirectoryW(ExtendedPath(candidate).c_str(), nullptr))
                    {
                        return _Fail(L"could not create the backup folder " + candidate + L": " + Win32ErrorText(::GetLastError()));
                    }
                    _backupFolder = candidate;
                    _WriteReadme(L"IN PROGRESS (if this stays, the move was cut off: the originals are still in their place)");
                    _result.steps.push_back(L"backup folder " + _backupFolder);

                    // 2. The originals copied into the backup, each proven by SHA-256.
                    if (_Injected(SessionFolderMoveStep::BackupCopies))
                    {
                        return _Fail(L"(test) the backup copies step failed");
                    }
                    const std::wstring backupProject = JoinPath(_backupFolder, LeafName(_plan.sourceProject));
                    if (!::CreateDirectoryW(ExtendedPath(backupProject).c_str(), nullptr))
                    {
                        return _Fail(L"could not create " + backupProject + L": " + Win32ErrorText(::GetLastError()));
                    }
                    if (!CopyFileVerified(_plan.transcript, JoinPath(backupProject, _id + L".jsonl"), _sourceHex, error))
                    {
                        return _Fail(error);
                    }
                    std::vector<TreeEntry> sidecarEntries;
                    if (!_plan.sidecar.empty())
                    {
                        if (!ListTree(_plan.sidecar, {}, sidecarEntries, error) || !CopyTreeVerified(_plan.sidecar, sidecarEntries, JoinPath(backupProject, _id), error))
                        {
                            return _Fail(error);
                        }
                    }
                    _result.steps.push_back(L"originals copied into the backup and verified (SHA-256 " + _sourceHex.substr(0, 12) + L"\x2026)");

                    // 3. The copies in the new project folder, under temporary names, each proven against the same digests.
                    if (_Injected(SessionFolderMoveStep::TargetCopies))
                    {
                        return _Fail(L"(test) the target copies step failed");
                    }
                    if (!IsDirectory(_plan.targetProject))
                    {
                        if (!::CreateDirectoryW(ExtendedPath(_plan.targetProject).c_str(), nullptr))
                        {
                            return _Fail(L"could not create " + _plan.targetProject + L": " + Win32ErrorText(::GetLastError()));
                        }
                        _targetProjectCreated = true;
                    }
                    const std::wstring tempTranscript = JoinPath(_plan.targetProject, L"." + _id + L".jsonl.am-move-" + _token);
                    std::wstring knownHex = _sourceHex;
                    if (!CopyFileVerified(_plan.transcript, tempTranscript, knownHex, error))
                    {
                        // A copy that failed half-way may have left its file: it is ours (COPY_FILE_FAIL_IF_EXISTS), so it goes.
                        _tempTranscript = Exists(tempTranscript) ? tempTranscript : std::wstring{};
                        return _Fail(error);
                    }
                    _tempTranscript = tempTranscript;
                    if (!_plan.sidecar.empty())
                    {
                        const std::wstring tempSidecar = JoinPath(_plan.targetProject, L"." + _id + L".am-move-" + _token);
                        const bool copied = CopyTreeVerified(_plan.sidecar, sidecarEntries, tempSidecar, error);
                        _tempSidecar = Exists(tempSidecar) ? tempSidecar : std::wstring{};
                        if (!copied)
                        {
                            return _Fail(error);
                        }
                    }
                    _result.steps.push_back(L"copies made in " + _plan.targetProject + L" and verified");
                }
                if (copiesMemory)
                {
                    // 4. The memory copied beside its place under a temporary name, every file proven.
                    if (_Injected(SessionFolderMoveStep::MemoryCopy))
                    {
                        return _Fail(L"(test) the memory copy step failed");
                    }
                    std::wstring error;
                    const std::wstring parent = ParentOf(_request.memoryTo);
                    if (!IsDirectory(parent))
                    {
                        if (!::CreateDirectoryW(ExtendedPath(parent).c_str(), nullptr))
                        {
                            return _Fail(L"could not create " + parent + L": " + Win32ErrorText(::GetLastError()));
                        }
                        _memoryParentCreated = true;
                    }
                    std::vector<TreeEntry> memoryEntries;
                    if (!ListTree(_request.memoryFrom, {}, memoryEntries, error))
                    {
                        return _Fail(error);
                    }
                    const std::wstring tempMemory = JoinPath(parent, L".memory.am-copy-" + _token);
                    const bool copied = CopyTreeVerified(_request.memoryFrom, memoryEntries, tempMemory, error);
                    _tempMemory = Exists(tempMemory) ? tempMemory : std::wstring{};
                    if (!copied)
                    {
                        return _Fail(error);
                    }
                    _result.steps.push_back(L"memory copied beside " + _request.memoryTo + L" and verified");
                }
                return true;
            }

            /// <summary>Steps 5-11: the source checked once more, the copies swapped into place, the originals retired.</summary>
            bool _Commit(bool movesFiles, bool copiesMemory)
            {
                if (movesFiles)
                {
                    // 5. Nothing wrote to the transcript while it was copied (the caller holds the start; this proves it).
                    if (_Injected(SessionFolderMoveStep::SourceUnchanged))
                    {
                        return _Fail(L"(test) the transcript changed while it was copied");
                    }
                    std::wstring nowHex;
                    uint64_t bytes = 0;
                    if (!HashFileSha256(_plan.transcript, nowHex, bytes))
                    {
                        return _Fail(L"could not read " + _plan.transcript + L" again");
                    }
                    if (nowHex != _sourceHex)
                    {
                        return _Fail(L"the transcript changed while it was copied (something wrote to it): nothing was moved");
                    }
                    // 6. The transcript's copy renamed into place. Never over a file: a transcript that appeared meanwhile wins.
                    if (_Injected(SessionFolderMoveStep::PlaceTranscript))
                    {
                        return _Fail(L"(test) placing the transcript failed");
                    }
                    const std::wstring placedTranscript = JoinPath(_plan.targetProject, _id + L".jsonl");
                    if (!::MoveFileExW(ExtendedPath(_tempTranscript).c_str(), ExtendedPath(placedTranscript).c_str(), 0))
                    {
                        return _Fail(L"could not put the transcript in place at " + placedTranscript + L": " + Win32ErrorText(::GetLastError()));
                    }
                    _placedTranscript = placedTranscript;
                    _tempTranscript.clear();
                    // 7. Its folder's copy renamed into place.
                    if (_Injected(SessionFolderMoveStep::PlaceSidecar))
                    {
                        return _Fail(L"(test) placing the transcript's folder failed");
                    }
                    if (!_tempSidecar.empty())
                    {
                        const std::wstring placedSidecar = JoinPath(_plan.targetProject, _id);
                        if (!::MoveFileExW(ExtendedPath(_tempSidecar).c_str(), ExtendedPath(placedSidecar).c_str(), 0))
                        {
                            return _Fail(L"could not put the transcript's folder in place at " + placedSidecar + L": " + Win32ErrorText(::GetLastError()));
                        }
                        _placedSidecar = placedSidecar;
                        _tempSidecar.clear();
                    }
                    _result.steps.push_back(L"copies renamed into place in " + _plan.targetProject);
                }
                if (copiesMemory)
                {
                    // 8. The memory's copy renamed into place; an EMPTY memory folder there gives way (one with files never
                    // gets here: the plan copies none then).
                    if (_Injected(SessionFolderMoveStep::PlaceMemory))
                    {
                        return _Fail(L"(test) placing the memory failed");
                    }
                    if (IsDirectory(_request.memoryTo))
                    {
                        if (!::RemoveDirectoryW(ExtendedPath(_request.memoryTo).c_str()))
                        {
                            return _Fail(L"the new folder's memory folder " + _request.memoryTo + L" is not empty: " + Win32ErrorText(::GetLastError()));
                        }
                        _emptyMemoryRemoved = true;
                    }
                    if (!::MoveFileExW(ExtendedPath(_tempMemory).c_str(), ExtendedPath(_request.memoryTo).c_str(), 0))
                    {
                        return _Fail(L"could not put the memory in place at " + _request.memoryTo + L": " + Win32ErrorText(::GetLastError()));
                    }
                    _memoryPlaced = true;
                    _tempMemory.clear();
                    _result.memoryCopied = true;
                    _result.steps.push_back(L"memory copied to " + _request.memoryTo);
                }
                if (movesFiles)
                {
                    // 9. THE POINT OF NO RETURN: the original transcript goes. Until here two complete copies of it exist (the
                    // original and the placed one) besides the backup; from here the placed one is the session's.
                    if (_Injected(SessionFolderMoveStep::RemoveOriginal))
                    {
                        return _Fail(L"(test) removing the original transcript failed");
                    }
                    const std::wstring original = ExtendedPath(_plan.transcript);
                    const DWORD attributes = ::GetFileAttributesW(original.c_str());
                    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY))
                    {
                        ::SetFileAttributesW(original.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
                    }
                    if (!::DeleteFileW(original.c_str()))
                    {
                        return _Fail(L"could not remove the original transcript " + _plan.transcript + L": " + Win32ErrorText(::GetLastError()));
                    }
                    _committed = true;
                    _result.transcriptNow = _placedTranscript;
                    _result.backupFolder = _backupFolder;
                    _result.steps.push_back(L"original transcript removed (its copy is in the backup)");
                    // 10. The original's folder goes too, as far as it can: whatever stays is in the backup and the new place.
                    if (!_plan.sidecar.empty())
                    {
                        if (_Injected(SessionFolderMoveStep::RemoveSidecar))
                        {
                            _result.leftovers.push_back(_plan.sidecar + L" (test: left in place)");
                        }
                        else
                        {
                            RemoveTree(_plan.sidecar, &_result.leftovers);
                        }
                        _result.steps.push_back(_result.leftovers.empty() ? std::wstring{ L"original transcript folder removed" } :
                                                                            L"original transcript folder removed except " + std::to_wstring(_result.leftovers.size()) + L" item(s)");
                    }
                    // 11. The README says it is done (a failed write is noted, never a failure: every file is where it belongs).
                    if (_Injected(SessionFolderMoveStep::Finish) || !_WriteReadme(L"DONE"))
                    {
                        _result.steps.push_back(L"the backup's README could not be rewritten (the move itself is done)");
                    }
                }
                else
                {
                    _committed = true; // a memory-only copy has no originals to retire: placing it was the whole move
                }
                return true;
            }

            /// <summary>
            /// Removes every copy this transaction made, newest first, and puts back an empty memory folder it took away. The
            /// originals were never touched (the rollback runs only before step 9). A copy that cannot be removed marks the
            /// result rollbackIncomplete and is named in its error.
            /// </summary>
            void _Rollback()
            {
                std::vector<std::wstring> stuck;
                const auto removeFile = [&stuck](const std::wstring& path) {
                    if (!path.empty() && Exists(path) && !::DeleteFileW(ExtendedPath(path).c_str()))
                    {
                        stuck.push_back(path);
                    }
                };
                const auto removeTree = [&stuck](const std::wstring& path) {
                    if (!path.empty() && !RemoveTree(path, nullptr))
                    {
                        stuck.push_back(path);
                    }
                };
                if (_memoryPlaced)
                {
                    removeTree(_request.memoryTo);
                }
                if (_emptyMemoryRemoved && !IsDirectory(_request.memoryTo))
                {
                    ::CreateDirectoryW(ExtendedPath(_request.memoryTo).c_str(), nullptr); // it was there, empty: it is again
                }
                removeTree(_tempMemory);
                if (_memoryParentCreated)
                {
                    ::RemoveDirectoryW(ExtendedPath(ParentOf(_request.memoryTo)).c_str()); // only when empty: nothing else lives there yet
                }
                removeTree(_placedSidecar);
                removeFile(_placedTranscript);
                removeTree(_tempSidecar);
                removeFile(_tempTranscript);
                if (_targetProjectCreated)
                {
                    ::RemoveDirectoryW(ExtendedPath(_plan.targetProject).c_str()); // only when empty (a failed removal above keeps it)
                }
                removeTree(_backupFolder);
                if (!stuck.empty())
                {
                    _result.rollbackIncomplete = true;
                    std::wstring list;
                    for (const auto& path : stuck)
                    {
                        list += (list.empty() ? L"" : L"; ") + path;
                    }
                    _result.error += L". The originals are untouched, but these copies could not be removed: " + list;
                }
                _result.steps.push_back(stuck.empty() ? std::wstring{ L"rolled back: every copy removed, the originals untouched" } :
                                                        L"rolled back except " + std::to_wstring(stuck.size()) + L" copy(ies)");
            }

            /// <summary>
            /// Writes the backup's README: what moved from where to where, the digest, and how to undo it by hand. Its first
            /// line never starts with the version snapshots' marker, so their prune never takes this folder.
            /// </summary>
            /// <param name="status">The status line's words.</param>
            /// <returns>True when the file was written.</returns>
            bool _WriteReadme(const std::wstring& status)
            {
                if (_backupFolder.empty())
                {
                    return false;
                }
                const std::wstring sourceName = LeafName(_plan.sourceProject);
                std::wstring text;
                text += L"Agentmaster moved a session to its folder's new place (doc/agentmaster/FOLDER_GATE.md).\r\n\r\n";
                text += L"Status: " + status + L"\r\n";
                text += L"When: " + _stamp + L"\r\n";
                text += L"Session: " + _id + L"\r\n";
                text += L"Old folder: " + _request.oldFolder + L"\r\n";
                text += L"New folder: " + _request.newFolder + L"\r\n";
                text += L"Transcript: " + _plan.transcript + L"\r\n    -> " + JoinPath(_plan.targetProject, _id + L".jsonl") + L"\r\n    (" +
                        std::to_wstring(_plan.transcriptBytes) + L" bytes" + (_sourceHex.empty() ? std::wstring{} : (L", SHA-256 " + _sourceHex)) + L")\r\n";
                if (!_plan.sidecar.empty())
                {
                    text += L"Its folder: " + _plan.sidecar + L"\r\n    -> " + JoinPath(_plan.targetProject, _id) + L"\r\n    (" + std::to_wstring(_plan.sidecarFiles) +
                            L" files, " + std::to_wstring(_plan.sidecarBytes) + L" bytes)\r\n";
                }
                text += L"Memory: " + (_plan.memoryCopies ? (L"copied " + _request.memoryFrom + L" -> " + _request.memoryTo + L" (the original stays)") : (L"not copied: " + _plan.memoryNote)) + L"\r\n\r\n";
                text += L"This folder holds the ORIGINALS as they were before the move: " + sourceName + L"\\" + _id + L".jsonl" +
                        (_plan.sidecar.empty() ? std::wstring{} : (L" and " + sourceName + L"\\" + _id + L"\\")) + L".\r\n";
                text += L"To undo the move by hand (with Agentmaster closed): delete the session's files in " + _plan.targetProject +
                        L", copy the files here back into " + _plan.sourceProject + L", and set the session's folder back in Agentmaster.\r\n";
                if (!_request.recordText.empty())
                {
                    text += L"\r\nThe session before the move:\r\n" + _request.recordText + L"\r\n";
                }
                return WriteTextFile(JoinPath(_backupFolder, L"README.txt"), text);
            }
        };
    }

    std::wstring ClaudeProjectFolderName(std::wstring_view folder)
    {
        std::wstring name;
        name.reserve(folder.size());
        // Per UTF-16 code unit, as JavaScript's /[^a-zA-Z0-9]/g sees the string: a surrogate pair is two units, two dashes.
        for (const wchar_t unit : folder)
        {
            const bool asciiAlnum = (unit >= L'a' && unit <= L'z') || (unit >= L'A' && unit <= L'Z') || (unit >= L'0' && unit <= L'9');
            name.push_back(asciiAlnum ? unit : L'-');
        }
        if (name.size() <= kClaudeProjectNameLimit)
        {
            return name;
        }
        // The hash of the WHOLE original path (not of the dashed name): e = (e << 5) - e + unit, kept to 32 bits signed like
        // JavaScript's |0, then Math.abs — taken in 64 bits, so abs(INT32_MIN) is 2147483648 as in JavaScript.
        int32_t hash = 0;
        for (const wchar_t unit : folder)
        {
            const uint32_t shifted = static_cast<uint32_t>(hash) << 5;
            hash = static_cast<int32_t>(shifted - static_cast<uint32_t>(hash) + static_cast<uint32_t>(static_cast<uint16_t>(unit)));
        }
        uint64_t magnitude = hash < 0 ? static_cast<uint64_t>(-static_cast<int64_t>(hash)) : static_cast<uint64_t>(hash);
        std::wstring base36;
        do
        {
            const auto digit = static_cast<unsigned>(magnitude % 36);
            base36.insert(base36.begin(), static_cast<wchar_t>(digit < 10 ? L'0' + digit : L'a' + (digit - 10)));
            magnitude /= 36;
        } while (magnitude != 0);
        return name.substr(0, kClaudeProjectNameLimit) + L"-" + base36;
    }

    WorkingFolderProbe ProbeWorkingFolder(const std::wstring& folder) noexcept
    {
        WorkingFolderProbe probe;
        try
        {
            if (folder.empty())
            {
                return probe; // no folder recorded: nothing to judge (the start behaves as it always did)
            }
            const DWORD attributes = ::GetFileAttributesW(ExtendedPath(folder).c_str());
            if (attributes != INVALID_FILE_ATTRIBUTES)
            {
                if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                {
                    probe.state = WorkingFolderState::NotAFolder;
                }
                return probe;
            }
            probe.error = ::GetLastError();
            switch (probe.error)
            {
            case ERROR_FILE_NOT_FOUND:
            case ERROR_PATH_NOT_FOUND:
            case ERROR_INVALID_NAME: // a path Windows cannot even parse: no start can use it
            case ERROR_DIRECTORY:
                probe.state = WorkingFolderState::Missing;
                break;
            case ERROR_NOT_READY: // a removable drive with no medium
            case ERROR_INVALID_DRIVE:
            case ERROR_BAD_NETPATH:
            case ERROR_BAD_NET_NAME:
            case ERROR_NETNAME_DELETED:
            case ERROR_UNEXP_NET_ERR:
            case ERROR_BAD_NET_RESP:
            case ERROR_DEV_NOT_EXIST:
                probe.state = WorkingFolderState::Unreachable;
                break;
            default:
                // Access denied and everything unexpected: the gate cannot tell, so it does not block (Present).
                probe.state = WorkingFolderState::Present;
                break;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: only ExtendedPath's allocation can throw — an unjudged folder is never blocked (Present).
            LogSwallowedException(L"ProbeWorkingFolder");
            probe = WorkingFolderProbe{};
        }
        return probe;
    }

    std::wstring WorkingFolderProblemText(const WorkingFolderProbe& probe)
    {
        switch (probe.state)
        {
        case WorkingFolderState::Missing:
            return L"doesn't exist any more: it was moved, renamed or deleted";
        case WorkingFolderState::NotAFolder:
            return L"is a file now, not a folder";
        case WorkingFolderState::Unreachable:
            return L"can't be reached: its drive or network share is not there (" + Win32ErrorText(probe.error) + L")";
        case WorkingFolderState::Present:
        default:
            return {};
        }
    }

    std::wstring NearestExistingFolder(const std::wstring& folder)
    {
        std::wstring current = NormalizedFolder(folder);
        while (!current.empty())
        {
            if (IsDirectory(current))
            {
                return current;
            }
            const std::wstring parent = ParentOf(current);
            if (parent.empty() || parent == current)
            {
                break;
            }
            current = parent;
        }
        return {};
    }

    bool SameWorkingFolder(const std::wstring& a, const std::wstring& b) noexcept
    {
        try
        {
            if (a.empty() || b.empty())
            {
                return false;
            }
            const std::wstring left = NormalizedFolder(a);
            const std::wstring right = NormalizedFolder(b);
            return ::CompareStringOrdinal(left.c_str(), static_cast<int>(left.size()), right.c_str(), static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
        }
        catch (...)
        {
            // Rule #18. Recovery: an allocation failure — "not the same" is the answer that changes nothing.
            LogSwallowedException(L"SameWorkingFolder");
            return false;
        }
    }

    std::wstring RerootPathUnderFolder(const std::wstring& path, const std::wstring& oldFolder, const std::wstring& newFolder)
    {
        if (path.empty() || oldFolder.empty() || newFolder.empty())
        {
            return path;
        }
        const std::wstring p = NormalizedFolder(path);
        const std::wstring from = NormalizedFolder(oldFolder);
        if (SameWorkingFolder(p, from))
        {
            return NormalizedFolder(newFolder);
        }
        // Under the folder: the folder's spelling, then a separator (a drive root already ends in one).
        const std::wstring prefix = from.back() == L'\\' ? from : from + L"\\";
        if (p.size() > prefix.size() &&
            ::CompareStringOrdinal(p.c_str(), static_cast<int>(prefix.size()), prefix.c_str(), static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL)
        {
            return JoinPath(NormalizedFolder(newFolder), p.substr(prefix.size()));
        }
        return path;
    }

    std::wstring ClaudeMemoryFolderFor(const std::wstring& projectsDir, const std::wstring& folder, const std::function<std::wstring(const std::wstring&)>& canonicalRootOf)
    {
        if (projectsDir.empty() || folder.empty())
        {
            return {};
        }
        std::wstring base = folder;
        if (canonicalRootOf)
        {
            if (const std::wstring root = canonicalRootOf(folder); !root.empty())
            {
                base = root;
            }
        }
        return JoinPath(JoinPath(projectsDir, ClaudeProjectFolderName(NormalizedFolder(base))), L"memory");
    }

    SessionFolderMovePlan PlanSessionFolderMove(const SessionFolderMoveRequest& request) noexcept
    {
        SessionFolderMovePlan plan;
        try
        {
            if (request.newFolder.empty() || !IsDirectory(request.newFolder))
            {
                plan.refusal = L"the folder " + request.newFolder + L" doesn't exist";
                return plan;
            }
            if (SameWorkingFolder(request.newFolder, request.oldFolder))
            {
                plan.refusal = L"that is the folder the session has already";
                return plan;
            }
            // The new project folder: Claude Code files a conversation under the folder it was STARTED in, spelled as the
            // start spelled it — the picker's answer is the spelling the session's next start will use.
            plan.targetProject = JoinPath(request.projectsDir, ClaudeProjectFolderName(NormalizedFolder(request.newFolder)));
            if (request.moveTranscript && !request.sessionId.empty() && !request.projectsDir.empty())
            {
                // Every project folder that files this conversation: one is a move, two is a conflict this never resolves.
                std::vector<std::wstring> found;
                WIN32_FIND_DATAW data{};
                HANDLE find = ::FindFirstFileExW(ExtendedPath(JoinPath(request.projectsDir, L"*")).c_str(), FindExInfoBasic, &data, FindExSearchLimitToDirectories, nullptr, FIND_FIRST_EX_LARGE_FETCH);
                if (find != INVALID_HANDLE_VALUE)
                {
                    do
                    {
                        const std::wstring name = data.cFileName;
                        if (name == L"." || name == L".." || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                        {
                            continue;
                        }
                        const std::wstring candidate = JoinPath(JoinPath(request.projectsDir, name), request.sessionId + L".jsonl");
                        const DWORD attributes = AttributesOf(candidate);
                        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                        {
                            found.push_back(candidate);
                        }
                    } while (::FindNextFileW(find, &data));
                    ::FindClose(find);
                }
                if (found.size() > 1)
                {
                    plan.refusal = L"the conversation is filed in " + std::to_wstring(found.size()) + L" project folders (" + found[0] + L", " + found[1] +
                                   L"): Agentmaster does not choose between them";
                    return plan;
                }
                if (found.size() == 1)
                {
                    plan.transcript = found[0];
                    plan.sourceProject = ParentOf(found[0]);
                    WIN32_FILE_ATTRIBUTE_DATA info{};
                    if (::GetFileAttributesExW(ExtendedPath(plan.transcript).c_str(), GetFileExInfoStandard, &info))
                    {
                        plan.transcriptBytes = (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
                    }
                    const std::wstring sidecar = JoinPath(plan.sourceProject, request.sessionId);
                    if (IsDirectory(sidecar))
                    {
                        plan.sidecar = sidecar;
                        std::vector<TreeEntry> entries;
                        std::wstring error;
                        if (!ListTree(sidecar, {}, entries, error))
                        {
                            plan.refusal = error;
                            return plan;
                        }
                        for (const auto& entry : entries)
                        {
                            if (entry.link)
                            {
                                plan.refusal = L"the transcript's folder holds a link (" + JoinPath(sidecar, entry.relative) + L"): it is not copied, so it is not moved";
                                return plan;
                            }
                            if (!entry.directory)
                            {
                                ++plan.sidecarFiles;
                                plan.sidecarBytes += entry.bytes;
                            }
                        }
                    }
                    plan.transcriptMoves = !SameWorkingFolder(plan.sourceProject, plan.targetProject);
                    if (plan.transcriptMoves &&
                        (Exists(JoinPath(plan.targetProject, request.sessionId + L".jsonl")) || Exists(JoinPath(plan.targetProject, request.sessionId))))
                    {
                        plan.refusal = L"the new folder's project (" + plan.targetProject + L") already holds a conversation with this id";
                        return plan;
                    }
                }
            }
            // The memory: copied only into a place that has none (no folder, or an empty one), never merged or overwritten.
            if (request.memoryFrom.empty() || request.memoryTo.empty())
            {
                plan.memoryNote = L"no project memory is involved";
            }
            else if (!IsDirectory(request.memoryFrom))
            {
                plan.memoryNote = L"the old folder has no project memory";
            }
            else if (SameWorkingFolder(request.memoryFrom, request.memoryTo))
            {
                plan.memoryNote = L"the new folder shares the old folder's project memory already";
            }
            else
            {
                std::vector<TreeEntry> fromEntries;
                std::wstring error;
                if (!ListTree(request.memoryFrom, {}, fromEntries, error))
                {
                    plan.memoryNote = L"the old folder's memory could not be read (" + error + L")";
                }
                else
                {
                    bool link = false;
                    uint32_t files = 0;
                    for (const auto& entry : fromEntries)
                    {
                        link = link || entry.link;
                        files += entry.directory ? 0u : 1u;
                    }
                    std::vector<TreeEntry> toEntries;
                    std::wstring toError;
                    const bool targetHasSome = IsDirectory(request.memoryTo) ? (!ListTree(request.memoryTo, {}, toEntries, toError) || !toEntries.empty()) : Exists(request.memoryTo);
                    if (files == 0)
                    {
                        plan.memoryNote = L"the old folder's project memory is empty";
                    }
                    else if (link)
                    {
                        plan.memoryNote = L"the old folder's memory holds a link, so it is not copied";
                    }
                    else if (targetHasSome)
                    {
                        plan.memoryNote = L"the new folder has project memory of its own: nothing is merged or overwritten";
                    }
                    else
                    {
                        plan.memoryCopies = true;
                        plan.memoryFiles = files;
                        plan.memoryNote = L"its " + std::to_wstring(files) + L" file(s) are copied; the original stays";
                    }
                }
            }
            plan.ok = true;
        }
        catch (...)
        {
            // Rule #18. Recovery: a refused plan (nothing may change); its words are best effort (no memory, no words).
            LogSwallowedException(L"PlanSessionFolderMove");
            plan = SessionFolderMovePlan{};
            try
            {
                plan.refusal = L"the move could not be planned (out of memory)";
            }
            catch (...)
            {
                LogSwallowedException(L"PlanSessionFolderMove (the refusal's words)");
            }
        }
        return plan;
    }

    SessionFolderMoveResult MoveSessionFolder(const SessionFolderMoveRequest& request, const SessionFolderMovePlan& plan) noexcept
    {
        SessionFolderMoveResult result;
        std::unique_ptr<MoveTransaction> transaction;
        try
        {
            if (!plan.ok)
            {
                // A refused plan moves nothing: its refusal is the answer (the copy can throw, hence inside the try).
                result.error = plan.refusal;
                return result;
            }
            transaction = std::make_unique<MoveTransaction>(request, plan, result);
            transaction->Run();
        }
        catch (...)
        {
            // Rule #18. Recovery: an allocation failure mid-move — undo what was made (the originals were not touched before
            // step 9).
            LogSwallowedException(L"MoveSessionFolder");
            if (transaction)
            {
                transaction->RollbackAfterException();
            }
            result.ok = false;
            try
            {
                result.error = L"the move failed (out of memory): every copy it made was removed";
            }
            catch (...)
            {
                // Rule #18. Recovery: no memory even for the words — the caller reads ok == false with an empty error.
                LogSwallowedException(L"MoveSessionFolder (the failure's words)");
            }
        }
        return result;
    }

    bool HashFileSha256(const std::wstring& path, std::wstring& hexDigest, uint64_t& bytes) noexcept
    {
        hexDigest.clear();
        bytes = 0;
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        HANDLE file = INVALID_HANDLE_VALUE;
        bool ok = false;
        try
        {
            file = ::CreateFileW(ExtendedPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (file != INVALID_HANDLE_VALUE && BCRYPT_SUCCESS(::BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
                BCRYPT_SUCCESS(::BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0)))
            {
                std::vector<unsigned char> block(kHashBlockBytes);
                ok = true;
                for (;;)
                {
                    DWORD read = 0;
                    if (!::ReadFile(file, block.data(), kHashBlockBytes, &read, nullptr))
                    {
                        ok = false;
                        break;
                    }
                    if (read == 0)
                    {
                        break; // the end of the file
                    }
                    if (!BCRYPT_SUCCESS(::BCryptHashData(hash, block.data(), read, 0)))
                    {
                        ok = false;
                        break;
                    }
                    bytes += read;
                }
                std::array<unsigned char, 32> digest{};
                if (ok && BCRYPT_SUCCESS(::BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0)))
                {
                    static constexpr wchar_t kHex[] = L"0123456789abcdef";
                    hexDigest.reserve(64);
                    for (const unsigned char b : digest)
                    {
                        hexDigest.push_back(kHex[b >> 4]);
                        hexDigest.push_back(kHex[b & 0x0F]);
                    }
                }
                else
                {
                    ok = false;
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the block or the digest text could not be allocated — a failed hash (the copy is not proven).
            LogSwallowedException(L"HashFileSha256");
            ok = false;
        }
        if (hash)
        {
            ::BCryptDestroyHash(hash);
        }
        if (algorithm)
        {
            ::BCryptCloseAlgorithmProvider(algorithm, 0);
        }
        if (file != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(file);
        }
        if (!ok)
        {
            hexDigest.clear();
        }
        return ok;
    }
}
