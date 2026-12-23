// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — Messaging, the CONVERSATION HOLD (see Messaging.h, MESSAGING.md §21.60, OBSERVER.md §22). One more TU of the service
// beside Messaging.cpp, Messaging.Inbound.cpp, Messaging.Note.cpp and the rest — one class, several files.
//
// The user's pick (2026-11-23, "Hold the tab (every start)", with "also make sure telegram supports this"): a managed tab's resume
// waits in its tab while another live claude runs its conversation (the gate, ClaudeSpawn.h BuildConversationHoldGateScript). The
// gate keeps a HELD file while it waits (ConversationHold.h). Telegram must say so: a phone user who sends a prompt to such a
// session sees nothing happen otherwise — the tab never starts its claude, so the prompt only waits.
//
// What lives here: the tick's hold pass (_holdTick — one notice per waiting gate, posted in the session's topic with ▶ Start anyway;
// a HELD file whose gate process is gone, left by a tab closed mid-wait, is removed), the button's action (_startHeldAnyway —
// the GO file naming the waiting gate), and the question the card's ⏎ Enter asks first (_conversationHoldWaiting, §21.61: the gate
// reads keys, and an Enter there would start the tab anyway). The words are MessagingHold.h. Nothing here talks to a window: the
// gate and the bot meet only through the two files, so the button works whichever window hosts the tab, and even while that
// window's UI thread is busy.
//
// Threads and locks: _holdTick runs on the tick thread and owns `_holdNoticesPosted` (no lock). _startHeldAnyway and
// _conversationHoldWaiting run on the poll thread (a tap) and read only the files. None takes a service lock around file I/O.

#include "Messaging.h"

#include <windows.h>

#include <iterator> // std::next (forgetting the notices of holds that ended)
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ClaudeSpawn.h" // LogNav, ShortId, LogSwallowedException
#include "ConversationHold.h" // the HELD / GO files: paths, ParseConversationHoldFile, ConversationHoldGoFileText
#include "MessagingHold.h" // the notice, the button's verb and label, the toasts
#include "ProcessInspect.h" // ProcessAlive: a HELD file of a gate whose PowerShell is gone is stale

namespace Agentmaster::Msg
{
    namespace
    {
        /// <summary>
        /// Reads a small file whole as UTF-8 text (a HELD file: a few hundred bytes). The gate writes it in one WriteAllText, which
        /// another reader may meet half-written for an instant: the parser then misses a field and the caller tries again next tick.
        /// </summary>
        /// <param name="path">The file.</param>
        /// <returns>Its text; "" when it cannot be read, is empty or is implausibly large (64 KB: not a HELD file).</returns>
        /// <exception cref="std::bad_alloc">The text could not be allocated.</exception>
        std::wstring ReadSmallUtf8File(const std::wstring& path)
        {
            const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return {};
            }
            std::string bytes;
            LARGE_INTEGER size{};
            if (::GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < (64 << 10))
            {
                bytes.resize(static_cast<size_t>(size.QuadPart));
                DWORD read = 0;
                if (::ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr))
                {
                    bytes.resize(read);
                }
                else
                {
                    bytes.clear();
                }
            }
            ::CloseHandle(h);
            if (bytes.empty())
            {
                return {};
            }
            const int n = ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
            if (n <= 0)
            {
                return {};
            }
            std::wstring text(static_cast<size_t>(n), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), n);
            return text;
        }

        /// <summary>
        /// Writes the GO file atomically (a temp sibling, then a move over the target), so the gate — which reads it every quarter
        /// second — never meets a half-written process id.
        /// </summary>
        /// <param name="path">The GO file (ConversationHoldGoPathIn).</param>
        /// <param name="text">Its text (ConversationHoldGoFileText: ASCII digits).</param>
        /// <returns>True when the file is in place; false otherwise (the caller logs why: the last error).</returns>
        bool WriteGoFileAtomic(const std::wstring& path, const std::wstring& text) noexcept
        {
            std::string bytes;
            bytes.reserve(text.size());
            for (const wchar_t c : text)
            {
                bytes.push_back(static_cast<char>(c & 0x7F)); // ASCII digits only (ConversationHoldGoFileText)
            }
            const std::wstring tmp = path + L".tmp";
            const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            DWORD written = 0;
            const BOOL ok = ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) && written == bytes.size();
            ::CloseHandle(h);
            if (!ok)
            {
                ::DeleteFileW(tmp.c_str());
                return false;
            }
            return ::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        }
    }

    void MessagingService::_holdTick(int64_t /*nowMs*/) noexcept
    {
        try
        {
            const std::wstring folder = _profile + L"\\" + std::wstring{ kConversationHoldFolder };
            std::unordered_set<std::wstring> waiting; // the conversations a live gate waits on now
            WIN32_FIND_DATAW fd{};
            const HANDLE find = ::FindFirstFileW((folder + L"\\*.held").c_str(), &fd);
            if (find != INVALID_HANDLE_VALUE)
            {
                do
                {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                    {
                        continue;
                    }
                    std::wstring name{ fd.cFileName };
                    constexpr std::wstring_view kSuffix = L".held";
                    if (name.size() <= kSuffix.size())
                    {
                        continue;
                    }
                    const std::wstring id = name.substr(0, name.size() - kSuffix.size());
                    if (!IsConversationHoldId(id))
                    {
                        continue; // not a file a gate wrote
                    }
                    const std::wstring path = folder + L"\\" + name;
                    const auto file = ParseConversationHoldFile(ReadSmallUtf8File(path));
                    if (!file)
                    {
                        continue; // being written this instant, or torn: the next tick reads it again
                    }
                    if (!ProcessAlive(file->gatePid))
                    {
                        // The gate's PowerShell is gone — its tab closed mid-wait, so its finally never ran. Nothing waits: the file
                        // goes, and a later gate of this conversation writes its own.
                        ::DeleteFileW(path.c_str());
                        _log(L"[msg] " + ShortId(id) + L" conversation hold: a stale HELD file removed (its gate process " + std::to_wstring(file->gatePid) + L" ended)");
                        continue;
                    }
                    waiting.insert(id);
                    if (const auto posted = _holdNoticesPosted.find(id); posted != _holdNoticesPosted.end() && posted->second == file->gatePid)
                    {
                        continue; // this gate's notice is in its topic already
                    }
                    const int64_t thread = _threadOf(id);
                    if (thread <= 0)
                    {
                        continue; // no topic (an idle session has none): looked at again next tick, in case one appears
                    }
                    // ONE notice per waiting gate (§21.60): it says why nothing runs, and its button starts the tab anyway. The send
                    // layer adds the session's title row at the marker; the button is stateless (the tap reads the HELD file again).
                    _reply(thread,
                           ConversationHoldNoticeHtml(*file),
                           false,
                           _buttons({ { { std::wstring{ kHoldStartAnywayLabel }, CardCallbackData(kCardVerbStartAnyway, id) } } }));
                    _holdNoticesPosted[id] = file->gatePid;
                    _log(L"[msg] " + ShortId(id) + L" conversation hold: notice posted (its tab waits; a live claude, pid " + std::to_wstring(file->holderPid) +
                         L", runs the conversation; gate process " + std::to_wstring(file->gatePid) + L")");
                } while (::FindNextFileW(find, &fd));
                ::FindClose(find);
            }
            // Forget the notices of holds that ended, so a NEW hold of the same conversation (another gate, later) is told again.
            for (auto it = _holdNoticesPosted.begin(); it != _holdNoticesPosted.end();)
            {
                it = waiting.count(it->first) != 0 ? std::next(it) : _holdNoticesPosted.erase(it);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: no notice this tick; the next tick reads the folder again (a notice already posted is never repeated:
            // _holdNoticesPosted keeps what it recorded before the throw).
            LogSwallowedException(L"MessagingService::_holdTick");
        }
    }

    std::wstring MessagingService::_startHeldAnyway(const std::wstring& sessionId)
    {
        HoldStartAnywayResult result = HoldStartAnywayResult::Failed;
        try
        {
            if (!IsConversationHoldId(sessionId))
            {
                return ConversationHoldStartAnywayToast(HoldStartAnywayResult::NotWaiting);
            }
            // Read the HELD file AT the tap: the button is stateless, and a gate that already started (or whose tab closed) must not
            // be "started" again — a GO file names one gate process, and only a live waiting gate gets one.
            const auto file = ParseConversationHoldFile(ReadSmallUtf8File(ConversationHoldHeldPathIn(_profile, sessionId)));
            if (!file || !ProcessAlive(file->gatePid))
            {
                result = HoldStartAnywayResult::NotWaiting;
            }
            else if (WriteGoFileAtomic(ConversationHoldGoPathIn(_profile, sessionId), ConversationHoldGoFileText(file->gatePid)))
            {
                result = HoldStartAnywayResult::Started;
            }
            else
            {
                const DWORD err = ::GetLastError();
                _log(L"[msg] " + ShortId(sessionId) + L" conversation hold: Start anyway could not write the GO file (Windows error " + std::to_wstring(err) + L")");
            }
            LogNav(L"remote telegram start-anyway " + ShortId(sessionId) + L" -> " +
                   (result == HoldStartAnywayResult::Started ? std::wstring{ L"started (gate process " + std::to_wstring(file->gatePid) + L")" } :
                    result == HoldStartAnywayResult::NotWaiting ? std::wstring{ L"not waiting" } :
                                                                  std::wstring{ L"failed" }));
        }
        catch (...)
        {
            // Rule #18. Recovery: the toast says it did not go through; nothing was written, so the tab keeps waiting.
            LogSwallowedException(L"MessagingService::_startHeldAnyway");
            result = HoldStartAnywayResult::Failed;
        }
        return ConversationHoldStartAnywayToast(result);
    }

    bool MessagingService::_conversationHoldWaiting(const std::wstring& sessionId) const
    {
        // §21.61: the card's ⏎ Enter asks this before it writes anything. An id not in claude's own form names no HELD file (the gate
        // gets one only for such an id), so it cannot be waiting - and it must never be spliced into a path.
        if (!IsConversationHoldId(sessionId))
        {
            return false;
        }
        // _startHeldAnyway's own test, so the two never disagree about a hold: the file parses (a torn or half-written one does not,
        // and reads as not waiting - the gate writes it in one call, so that lasts an instant) and its gate process lives (a gate
        // killed with its tab leaves the file behind, which the tick's hold pass removes).
        const auto file = ParseConversationHoldFile(ReadSmallUtf8File(ConversationHoldHeldPathIn(_profile, sessionId)));
        return file && ProcessAlive(file->gatePid);
    }
}
