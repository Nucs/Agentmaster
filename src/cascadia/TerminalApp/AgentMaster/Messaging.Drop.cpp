// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the Telegram service's FILES (MESSAGING.md §21.68): a file dropped in a session's topic reaches Claude, its caption the
// prompt. The rules, the names and the texts are pure (MessagingDrop.h, MessagingModels.h ReadDropCaption); Messaging.h's §21.68
// section has the shape. Plain C++ (no WinRT, no PCH).
//
// The way of one message:
//   poll thread  _dropTake: the caption read (a command is refused before any download), 👀, a batch in its topic's lane (§21.43) — so
//                what the user sends next waits behind it — and a record that lets the next start take it again if a stop comes first
//   drop thread  _dropLoop: getFile + the bytes → %TEMP%\agentmaster\<tag>\<id>-<name>; an album is one batch, closed by quiet
//   tick thread  _voiceTick → _dropDeliver: with words, the message is read as the text it stands for (_handleTopicMessage: queued, sent
//                by /steer, taken by an open question card, asked about as backlog); without, the file WAITS for the next plain message
//                (_joinWaitingDrop) and _dropTick posts the notice with ▶ Send it alone and 🗑 Drop it
//
// The way of a file sent as a REPLY (§21.69; the user, 2026-12-26: "they are 'linked' to that message and will be attached to the prompt I
// sent"): when that message still waits in the queue, the file becomes a part of its prompt right away (_dropLink) and is downloaded in the
// background (_dropFetchAhead); nothing waits for the download, since the check before the send fetches what is not in yet. When what it
// replies to may still be in the topic's lane, it is held behind that. When Claude has the message already, it waits for the next one, and
// the notice says why. In the voice2text topic the same reply links it to a text (_dropInVoiceText → Messaging.VoiceText.cpp).
//
// The copies are TEMPORARY (the user's pick): deleted once Windows has restarted, and one that a waiting prompt still needs is fetched
// from Telegram again just before that prompt goes (_dropFetchMissing).

#include "Messaging.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <unordered_set>
#include <utility>

#include "ClaudeSpawn.h" // LogNav, ShortId, LogSwallowedException
#include "SessionRegistry.h"

namespace Agentmaster::Msg
{
    namespace
    {
        /// <summary>How often a file's download is tried before the user is told.</summary>
        constexpr int kDropTries = 3;
        /// <summary>The most interrupted downloads the state keeps for the next start (a cap no real use reaches: each lives for seconds).</summary>
        constexpr size_t kPendingDropsMax = 60;
        /// <summary>The most refused albums remembered: each is needed only for the second its other items take to come.</summary>
        constexpr size_t kRefusedAlbumsMax = 20;
        /// <summary>The same for the albums that were linked (LinkedAlbum).</summary>
        constexpr size_t kLinkedAlbumsMax = 20;

        /// <summary>Now, as Unix ms.</summary>
        /// <returns>The time.</returns>
        int64_t WallMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }

        /// <summary>The PC's uptime clock: an album's quiet time must not move when the wall clock is set.</summary>
        /// <returns>Milliseconds since Windows started.</returns>
        int64_t UptimeMs() noexcept
        {
            return static_cast<int64_t>(::GetTickCount64());
        }

        /// <summary>
        /// %TEMP%\agentmaster, in a spelling Claude's input box can hold. %TEMP% is the real folder for a packaged Agentmaster too (measured
        /// 2026-12-24 with the package's identity: a write to %LOCALAPPDATA% was redirected to the package's own copy, one to %TEMP% was not),
        /// so claude.exe, a process outside the package, finds the file.
        /// </summary>
        /// <returns>The folder without a trailing backslash ("" when Windows names no temp folder).</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring DropRootFolder()
        {
            wchar_t buffer[MAX_PATH + 1]{};
            const DWORD length = ::GetTempPathW(MAX_PATH + 1, buffer);
            if (length == 0 || length > MAX_PATH)
            {
                return {};
            }
            std::wstring temp(buffer, length);
            const auto ascii = [](const std::wstring& s) { return std::all_of(s.begin(), s.end(), [](wchar_t c) { return c < 0x80; }); };
            if (!ascii(temp))
            {
                // A user name in Hebrew, say: right-to-left letters in the prompt make its delivery impossible (MessagingDrop.h), so the
                // 8.3 spelling is used where the drive keeps one. Without it the path stays: most other letters are typed as they are.
                wchar_t shortName[MAX_PATH + 1]{};
                const DWORD n = ::GetShortPathNameW(temp.c_str(), shortName, MAX_PATH + 1);
                if (const std::wstring spelled(shortName, n <= MAX_PATH ? n : 0); !spelled.empty() && ascii(spelled))
                {
                    temp = spelled;
                }
            }
            while (!temp.empty() && temp.back() == L'\\')
            {
                temp.pop_back();
            }
            return temp + L"\\" + std::wstring{ kDropFolderName };
        }

        /// <summary>
        /// Writes a file's temporary copy: whole or not at all (a .part file, then a rename), flagged temporary, so Windows keeps it in
        /// memory while it can and cleaners know it for what it is.
        /// </summary>
        /// <param name="path">Where (…\agentmaster\&lt;tag&gt;\&lt;name&gt;; the two folders are made).</param>
        /// <param name="bytes">The file.</param>
        /// <returns>Why it could not be written ("" = it is there): no markup, no full stop.</returns>
        /// <exception cref="std::bad_alloc">If a path cannot be allocated.</exception>
        std::wstring SaveDropCopy(const std::wstring& path, const std::string& bytes)
        {
            const size_t leaf = path.rfind(L'\\');
            const size_t tag = leaf == std::wstring::npos || leaf == 0 ? std::wstring::npos : path.rfind(L'\\', leaf - 1);
            if (tag == std::wstring::npos)
            {
                return L"Windows names no temp folder";
            }
            ::CreateDirectoryW(path.substr(0, tag).c_str(), nullptr); // there already, nearly always: the create below tells
            ::CreateDirectoryW(path.substr(0, leaf).c_str(), nullptr);
            // Each thread writes a part file of its own: the drop thread and the check before a send may fetch one file side by side.
            const std::wstring part = path + L"." + std::to_wstring(::GetCurrentThreadId()) + L".part";
            DWORD error = ERROR_SUCCESS;
            const HANDLE file = ::CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
            if (file == INVALID_HANDLE_VALUE)
            {
                error = ::GetLastError();
            }
            else
            {
                DWORD written = 0;
                if (!::WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr))
                {
                    error = ::GetLastError();
                }
                else if (written != bytes.size())
                {
                    error = ERROR_DISK_FULL; // WriteFile succeeds with fewer bytes only when no more fit
                }
                ::CloseHandle(file);
                bool there = false;
                if (error == ERROR_SUCCESS && !::MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
                {
                    error = ::GetLastError();
                    // The other thread put the same file there a moment ago, and Claude may be reading it already: that one serves.
                    there = ::GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
                }
                if (error != ERROR_SUCCESS)
                {
                    ::DeleteFileW(part.c_str());
                }
                if (there)
                {
                    return {};
                }
            }
            if (error == ERROR_SUCCESS)
            {
                return {};
            }
            return error == ERROR_DISK_FULL ? std::wstring{ L"the PC's temp folder is full" } : L"the PC could not save it in its temp folder (error " + std::to_wstring(error) + L")";
        }
    }

    // ===== taking a file ===================================================================================================

    std::wstring MessagingService::_dropPathFor(int64_t messageId, const DroppedFile& f) const
    {
        return DropRootFolder() + L"\\" + DropProfileTag(_profile) + L"\\" + SafeDropFileName(messageId, f);
    }

    DropFile MessagingService::_dropFileOf(const json::Value& msg, const DroppedFile& f, bool eyes) const
    {
        DropFile file;
        file.messageId = msg.I64At(L"message_id", 0);
        file.fileId = f.fileId;
        file.uniqueId = f.uniqueId;
        file.name = f.name;
        file.path = _dropPathFor(file.messageId, f);
        file.eyes = eyes;
        return file;
    }

    void MessagingService::_dropAddLocked(DropBatch& b, const json::Value& msg, const DroppedFile& f, std::wstring path)
    {
        DropItem item;
        item.file.messageId = msg.I64At(L"message_id", 0);
        item.file.fileId = f.fileId;
        item.file.uniqueId = f.uniqueId;
        item.file.name = f.name;
        item.file.path = std::move(path);
        item.file.eyes = b.items.empty(); // the first message wears the 👀 (Telegram puts an album's reaction on its first item anyway)
        item.size = f.size;
        item.why = DropUnusableWhy(f);
        item.settled = !item.why.empty();
        const DropCaption caption = ReadDropCaption(msg.StrAt(L"caption"));
        if (caption.kind == DropCaptionKind::Prompt || caption.kind == DropCaptionKind::Steer)
        {
            if (b.words.empty())
            {
                b.words = caption.words;
                b.message = msg; // the prompt's message is the one that says it: its reactions, its edits, a ❌ under it
            }
            else
            {
                b.words += L"\n" + caption.words;
            }
            b.steer = b.steer || caption.kind == DropCaptionKind::Steer;
        }
        if (b.items.empty() && b.message.type != json::Value::Type::Obj)
        {
            b.message = msg;
        }
        b.items.push_back(std::move(item));
        if (!b.album.empty())
        {
            b.closeAtMs = UptimeMs() + b.quietMs;
        }
    }

    void MessagingService::_dropNotePending(int64_t threadId, const json::Value& msg)
    {
        auto o = json::Value::MkObj();
        o.Set(L"run", json::Value::MkNum(static_cast<double>(_startedMs)));
        o.Set(L"thread", json::Value::MkNum(static_cast<double>(threadId)));
        o.Set(L"message", msg);
        std::lock_guard lk{ _mtx };
        auto& pending = _state.pendingDrops;
        pending.push_back(std::move(o));
        if (pending.size() > kPendingDropsMax)
        {
            pending.erase(pending.begin());
        }
        _stateDirty = true;
    }

    void MessagingService::_dropForgetPending(const std::vector<int64_t>& messageIds)
    {
        std::lock_guard lk{ _mtx };
        auto& pending = _state.pendingDrops;
        const auto done = [&](const json::Value& p) {
            const json::Value* m = p.Find(L"message");
            return !m || std::find(messageIds.begin(), messageIds.end(), m->I64At(L"message_id", 0)) != messageIds.end();
        };
        pending.erase(std::remove_if(pending.begin(), pending.end(), done), pending.end());
        _stateDirty = true;
    }

    bool MessagingService::_dropJoinAlbum(const json::Value& msg, const DroppedFile& file, int64_t threadId)
    {
        const std::wstring album = msg.StrAt(L"media_group_id");
        if (album.empty())
        {
            return false;
        }
        const int64_t messageId = msg.I64At(L"message_id", 0);
        const std::wstring path = _dropPathFor(messageId, file);
        bool refused = false;
        bool known = false;
        {
            std::lock_guard lk{ _voiceMtx };
            refused = std::find(_dropRefusedAlbums.begin(), _dropRefusedAlbums.end(), album) != _dropRefusedAlbums.end();
            known = std::any_of(_dropBatches.begin(), _dropBatches.end(), [&](const auto& b) { return b->threadId == threadId && b->album == album; });
        }
        if (refused)
        {
            return true; // answered under its first item
        }
        if (!known)
        {
            return false; // its first item, or its batch closed already (an item that came late starts a batch of its own)
        }
        _dropNotePending(threadId, msg);
        bool joined = false;
        {
            std::lock_guard lk{ _voiceMtx };
            for (const auto& b : _dropBatches)
            {
                if (b->threadId == threadId && b->album == album)
                {
                    _dropAddLocked(*b, msg, file, path);
                    joined = true;
                    break;
                }
            }
        }
        if (!joined)
        {
            _dropForgetPending({ messageId }); // closed between the two looks: _dropTake takes it as a message of its own, with its own record
            return false;
        }
        _dropCv.notify_all();
        _log(L"[msg] thread " + std::to_wstring(threadId) + L" file message " + std::to_wstring(messageId) + L" joins its album (" + DropShownName(file.name) + L", " +
             std::to_wstring(file.size / 1024) + L" KB)");
        return true;
    }

    bool MessagingService::_dropTake(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool bindHandingOver, bool edited, bool heldByNewThread, bool fromLane)
    {
        const std::optional<DroppedFile> file = DroppedFileOf(msg);
        if (!file)
        {
            return false;
        }
        const int64_t messageId = msg.I64At(L"message_id", 0);
        if (fromLane && !edited)
        {
            _dropForgetPending({ messageId }); // recorded when it was held there; a download it still needs records it anew
        }
        if (!edited && _dropJoinAlbum(msg, *file, threadId))
        {
            return true;
        }
        const std::wstring album = msg.StrAt(L"media_group_id");
        DropRoute route = DropRoute::Take;
        {
            std::lock_guard lk{ _mtx };
            const bool orphan = std::find(_state.orphanThreads.begin(), _state.orphanThreads.end(), threadId) != _state.orphanThreads.end();
            route = DecideDropRoute(!sessionId.empty(), bindHandingOver, threadId, _state.searchThreadId, _state.voiceTextThreadId, orphan);
        }
        if (edited)
        {
            if (route == DropRoute::HoldForNewThread)
            {
                _holdForNewThread(threadId, msg, true); // the wizard's copy takes the edit
                return true;
            }
            if (route == DropRoute::LinkToText)
            {
                return false; // one that waits in the lane takes the edit there (the caller asks it); a text keeps the words it got
            }
            // In a session's topic: a file still coming in or waiting, else (false) the caller looks in the bind that still hands over and
            // for a queued prompt, as for any edited message.
            return (route != DropRoute::Take && route != DropRoute::HoldInBind) || _dropEdited(msg, *file, sessionId, threadId);
        }
        if (route == DropRoute::LinkToText)
        {
            _dropInVoiceText(msg, threadId, fromLane); // before the refusals: a caption there is words, whatever it looks like, and nothing is downloaded yet
            return true;
        }

        // Everything that refuses a file, BEFORE a download or a folder pick: its thread, a caption that is a command, its size, a closed
        // session. An album is answered once, under this first item; one file of it over the limit does not refuse the others.
        const DropCaption caption = ReadDropCaption(msg.StrAt(L"caption"));
        std::wstring refusal = DropRouteRefusalText(route);
        if (refusal.empty() && caption.kind == DropCaptionKind::Refused)
        {
            refusal = DropCommandCaptionHtml(caption.name);
        }
        if (refusal.empty() && album.empty() && file->size > static_cast<int64_t>(kDropMaxBytes))
        {
            refusal = DropFailedHtml({ DropShownName(file->name) + L": " + DropTooLargeWhy(file->size) });
        }
        if (refusal.empty() && route == DropRoute::Take)
        {
            const auto s = _session(sessionId);
            if (!s || !s->live)
            {
                refusal = L"This session is closed. Resume it from the \U0001F50E Search topic.";
            }
        }
        if (!refusal.empty())
        {
            if (!album.empty())
            {
                std::lock_guard lk{ _voiceMtx };
                _dropRefusedAlbums.push_back(album);
                if (_dropRefusedAlbums.size() > kRefusedAlbumsMax)
                {
                    _dropRefusedAlbums.pop_front();
                }
            }
            _reply(threadId, refusal, false, json::Value{}, messageId);
            LogNav(L"remote telegram file thread=" + std::to_wstring(threadId) + L" -> refused");
            return true;
        }
        if (route == DropRoute::OpenThread)
        {
            _dropInMainView(msg);
            return true;
        }
        if (route != DropRoute::Take)
        {
            _log(L"[msg] thread " + std::to_wstring(threadId) + L" holds a file for its new session (message " + std::to_wstring(messageId) + L")");
            _holdForNewThread(threadId, msg, false); // 👀 and the picker; the hand-over brings it back with the session
            return true;
        }
        const DropLinked linked = _dropLink(msg, *file, sessionId, threadId, heldByNewThread, fromLane);
        if (linked == DropLinked::Done)
        {
            return true; // §21.69: it goes with the message it replies to
        }

        auto batch = std::make_shared<DropBatch>();
        batch->threadId = threadId;
        batch->album = album;
        batch->late = linked == DropLinked::Late;
        batch->quietMs = album.empty() ? 0 : (heldByNewThread ? kDropHeldAlbumQuietMs : kDropAlbumQuietMs);
        _dropAddLocked(*batch, msg, *file, _dropPathFor(messageId, *file)); // nobody else has the batch yet: no lock needed
        VoiceLaneItem item;
        item.drop = batch;
        item.held = heldByNewThread;
        // D2 is judged at ARRIVAL: a slow download never makes a live message a backlog question.
        item.liveAtArrival = heldByNewThread || !IsBacklogUpdate(msg.I64At(L"date", 0) * 1000, WallMs());
        item.sessionId = sessionId;
        item.msg = msg;
        item.threadId = threadId;
        const size_t words = batch->words.size(); // for the log below, when the batch is no longer this thread's alone
        _dropNotePending(threadId, msg);
        bool stopping = false;
        {
            std::lock_guard lk{ _voiceMtx };
            stopping = _voiceStopping;
            if (!stopping)
            {
                item.seq = ++_voiceSeq;
                auto& lane = _voiceLanes[threadId]; // read in its turn; its download starts now
                if (fromLane)
                {
                    lane.push_front(std::move(item)); // this IS its turn: what was sent after it waits in the lane already
                }
                else
                {
                    lane.push_back(std::move(item));
                }
                _dropBatches.push_back(batch);
            }
        }
        if (stopping)
        {
            _log(L"[msg] " + ShortId(sessionId) + L" file message " + std::to_wstring(messageId) + L" came while the bot stops: the next start takes it");
            return true;
        }
        _dropCv.notify_all();
        _react(messageId, kVoiceHeardMark); // 👀 while it is downloaded; its prompt's ✍ takes its place
        // Any action in a topic marks its session READ on the PC — now, as a file without words is read by nothing else until they come.
        _registry->UpdateQuiet(sessionId, [](SessionInfo& s) { s.readUnixMs = WallMs(); });
        _log(L"[msg] " + ShortId(sessionId) + L" file message " + std::to_wstring(messageId) + L" is taken (" + DropShownName(file->name) + L", " + std::to_wstring(file->size / 1024) +
             L" KB" + (album.empty() ? L"" : L", an album") + (words == 0 ? L", no caption" : L", caption " + std::to_wstring(words) + L" chars") + L")");
        LogNav(L"remote telegram file " + ShortId(sessionId) + L" msg=" + std::to_wstring(messageId) + (words == 0 ? L" no-caption" : L" caption"));
        return true;
    }

    // ===== a file sent as a reply (§21.69) =================================================================================

    MessagingService::DropLinked MessagingService::_dropLink(const json::Value& msg, const DroppedFile& file, const std::wstring& sessionId, int64_t threadId, bool heldByNewThread, bool fromLane)
    {
        const DropCaption caption = ReadDropCaption(msg.StrAt(L"caption"));
        if (caption.kind == DropCaptionKind::Refused || caption.kind == DropCaptionKind::Steer || (!caption.words.empty() && caption.words.front() == L'/'))
        {
            return DropLinked::No; // a command is a prompt of its own: in the middle of another one it would be plain words
        }
        const int64_t messageId = msg.I64At(L"message_id", 0);
        const std::wstring album = msg.StrAt(L"media_group_id");
        const json::Value* quoted = QuotedMessageOf(msg, threadId);
        const int64_t repliedTo = quoted ? quoted->I64At(L"message_id", 0) : 0;
        std::optional<LinkedAlbum> before; // an earlier item of its album is linked already: it follows that one
        bool behindLane = false; // the topic's lane still holds something: what it replies to may be in there
        bool behindAlbum = false; // ... or an earlier item of its album is
        {
            std::lock_guard lk{ _voiceMtx };
            const auto known = std::find_if(_dropLinkedAlbums.begin(), _dropLinkedAlbums.end(), [&](const LinkedAlbum& a) { return !album.empty() && a.threadId == threadId && a.album == album; });
            if (known != _dropLinkedAlbums.end())
            {
                before = *known;
            }
            if (const auto lane = _voiceLanes.find(threadId); !fromLane && lane != _voiceLanes.end())
            {
                behindLane = true;
                behindAlbum = std::any_of(lane->second.begin(), lane->second.end(), [&album](const VoiceLaneItem& x) {
                    return !album.empty() && !x.isVoice && !x.drop && x.msg.StrAt(L"media_group_id") == album;
                });
            }
        }
        if (repliedTo <= 0 && !before && !behindAlbum)
        {
            return DropLinked::No; // the usual case: it replies to nothing
        }
        QueueReplyTarget target;
        {
            std::lock_guard lk{ _mtx };
            target = _queueReplyTargetLocked(repliedTo);
        }
        std::wstring promptId; // the waiting prompt it goes with
        bool went = false; // Claude has that message already
        if (const auto s = _session(sessionId))
        {
            // The newest first: a message that was queued again stands in the queue twice, and only the last one can still wait.
            for (auto q = s->queue.rbegin(); q != s->queue.rend() && promptId.empty(); ++q)
            {
                if (!IsTopicPrompt(*q) || !(before ? q->id == before->promptId : QueueReplyMeans(target, *q)))
                {
                    continue;
                }
                std::wstring folder;
                if (!PromptWaits(*q))
                {
                    went = went || q->status == PromptStatus::Sent;
                }
                else if (!ParseAddDirCommandText(q->text, folder)) // /add-dir's argument is a folder: a file behind it would break the path
                {
                    promptId = q->id;
                }
            }
        }
        if (!promptId.empty())
        {
            const std::wstring why = DropUnusableWhy(file); // a file of an album only: one sent alone was refused before this
            const DropFile copy = _dropFileOf(msg, file, false);
            const std::vector<std::wstring> paths = why.empty() ? std::vector<std::wstring>{ copy.path } : std::vector<std::wstring>{};
            if (why.empty())
            {
                _dropFetchAhead({ copy }); // before the prompt names it: the prompt may go the moment it does
            }
            LinkedAlbum now{ album, threadId, promptId, 0, before ? before->partId : 0 };
            bool linked = false;
            std::wstring_view mark; // the reaction its part shows from now on ("" = the one it has)
            std::vector<int64_t> ids;
            _registry->Update(sessionId, [&](SessionInfo& live) {
                const auto q = std::find_if(live.queue.begin(), live.queue.end(), [&promptId](const QueuedPrompt& x) { return x.id == promptId; });
                if (q == live.queue.end() || !PromptWaits(*q))
                {
                    return; // it went since the look above: the scheduler read its text in the update that marked it sent
                }
                now.behind = before ? before->behind : PromptHasMessage(*q, target.messageId) ? target.messageId : target.standsFor;
                if (!paths.empty() || !caption.words.empty())
                {
                    const std::wstring_view had = now.partId == 0 ? std::wstring_view{} : WaitingMarkOf(*q, now.partId);
                    now.partId = LinkDropToPrompt(*q, now.behind, now.partId, messageId, caption.words, paths);
                    mark = WaitingMarkOf(*q, now.partId);
                    mark = mark == had ? std::wstring_view{} : mark; // an album wears one for all of its items
                }
                ids = PromptMessageIds(*q);
                live.readUnixMs = WallMs(); // any action in a topic marks its session READ on the PC
                linked = true;
            });
            if (linked)
            {
                if (!album.empty())
                {
                    std::lock_guard lk{ _voiceMtx };
                    _dropLinkedAlbums.erase(std::remove_if(_dropLinkedAlbums.begin(), _dropLinkedAlbums.end(), [&now](const LinkedAlbum& a) { return a.threadId == now.threadId && a.album == now.album; }),
                                            _dropLinkedAlbums.end());
                    _dropLinkedAlbums.push_back(now);
                    if (_dropLinkedAlbums.size() > kLinkedAlbumsMax)
                    {
                        _dropLinkedAlbums.pop_front();
                    }
                }
                {
                    std::lock_guard lk{ _mtx };
                    const int64_t was = before ? before->partId : 0;
                    if (was != 0 && was != now.partId)
                    {
                        // This item has the caption, so the part is named by it now: what stood for the old name stands for the new one.
                        for (auto& pair : _voiceEchoNotes)
                        {
                            pair.second = pair.second == was ? now.partId : pair.second;
                        }
                        _voiceEchoNotes[was] = now.partId;
                    }
                    if (now.partId != 0 && now.partId != messageId)
                    {
                        _voiceEchoNotes[messageId] = now.partId; // a ❌ or ➕ REPLY to any picture of the album means its part (§21.57.7)
                    }
                    while (_voiceEchoNotes.size() > kVoiceEchoNotesMax)
                    {
                        _voiceEchoNotes.erase(_voiceEchoNotes.begin());
                    }
                    ++_ticketGen[promptId]; // its line names the file
                    _stateDirty = true;
                    _tickRequested = true;
                }
                _tickCv.notify_all();
                _noteReactedWhere(promptId, sessionId, std::move(ids)); // its mark comes off with the prompt's, by whatever way that leaves the queue
                if (!mark.empty())
                {
                    _react(now.partId, mark);
                }
                if (!why.empty())
                {
                    _reply(threadId, DropNotLinkedHtml({ DropShownName(file.name) + L": " + why }), false, json::Value{}, messageId);
                }
                _noteTopicPosted(threadId); // the user's message is the bottom of the topic now: the sticky card follows it (§21.5)
                _log(L"[msg] " + ShortId(sessionId) + L" file message " + std::to_wstring(messageId) + L" replies to a waiting message (" + DropShownName(file.name) + L", " +
                     std::to_wstring(file.size / 1024) + L" KB, caption " + std::to_wstring(caption.words.size()) + L" chars): " +
                     (why.empty() ? std::wstring{ L"linked to" } : L"not taken (" + why + L"); its caption, if any, goes with") + L" prompt " + ShortId(promptId));
                LogNav(L"remote telegram file " + ShortId(sessionId) + L" msg=" + std::to_wstring(messageId) + L" -> linked");
                return DropLinked::Done;
            }
            went = true;
        }
        if (behindLane && (behindAlbum || !went))
        {
            // What it replies to is not in the queue. It may be on its way there: a typed message, a voice note or another file that the lane
            // still holds. So it waits behind them, and asks again in its turn.
            _dropNotePending(threadId, msg); // before the tick can take it out again: a record made after that would never be forgotten
            if (_holdInLane(msg, sessionId, threadId, false, heldByNewThread))
            {
                _react(messageId, kVoiceHeardMark);
                _registry->UpdateQuiet(sessionId, [](SessionInfo& s) { s.readUnixMs = WallMs(); });
                _log(L"[msg] " + ShortId(sessionId) + L" file message " + std::to_wstring(messageId) + L" waits behind what its topic still works on: it may reply to that");
                return DropLinked::Done;
            }
            _dropForgetPending({ messageId });
            return _dropLink(msg, file, sessionId, threadId, heldByNewThread, true); // the lane ran empty meanwhile: what was in it can be found now
        }
        return went && caption.words.empty() ? DropLinked::Late : DropLinked::No; // with words of its own it is a prompt of its own
    }

    void MessagingService::_dropFetchAhead(const std::vector<DropFile>& files)
    {
        auto batch = std::make_shared<DropBatch>(); // in no lane: nobody reads it, and nothing waits for it
        for (const auto& f : files)
        {
            DropItem item;
            item.file = f;
            item.file.eyes = false; // only the record that puts a mark says so
            {
                std::lock_guard lk{ _mtx };
                RememberDropFile(_state.dropFiles, item.file);
                _stateDirty = true;
            }
            if (::GetFileAttributesW(f.path.c_str()) == INVALID_FILE_ATTRIBUTES)
            {
                batch->items.push_back(std::move(item));
            }
        }
        if (batch->items.empty())
        {
            return;
        }
        {
            std::lock_guard lk{ _voiceMtx };
            if (_voiceStopping)
            {
                return; // the check before the prompt's send fetches them (_dropFetchMissing)
            }
            _dropBatches.push_back(std::move(batch));
        }
        _dropCv.notify_all();
    }

    void MessagingService::_dropPutWaiting(int64_t threadId, const std::wstring& sessionId, const std::vector<DropFile>& files, const std::wstring& words, const std::vector<std::wstring>& failed, bool late)
    {
        std::lock_guard lk{ _mtx };
        WaitingDrop& w = _state.waitingDrops[threadId];
        if (w.files.empty())
        {
            w.serial = ++_dropSerial;
        }
        w.sessionId = sessionId;
        w.files.insert(w.files.end(), files.begin(), files.end());
        w.words += (w.words.empty() || words.empty() ? L"" : L"\n") + words;
        w.failed.insert(w.failed.end(), failed.begin(), failed.end());
        w.late = w.late || late;
        w.noticeDue = true;
        _stateDirty = true;
    }

    void MessagingService::_dropWaitAgain(const std::wstring& sessionId, const std::vector<RemotePromptPart>& parts)
    {
        const int64_t threadId = _threadOf(sessionId);
        std::vector<DropFile> files;
        std::wstring words;
        for (const auto& part : parts)
        {
            if (!part.linked || threadId <= 0)
            {
                continue;
            }
            const std::wstring own = DropWordsOf(part.text);
            words += (words.empty() || own.empty() ? L"" : L"\n") + own;
            bool first = true;
            for (const std::wstring& path : DropPathsIn(part.text))
            {
                DropFile f;
                f.messageId = part.messageId;
                f.name = DropNameOfPath(path); // one the bot no longer remembers still has its copy, and a name in it
                {
                    std::lock_guard lk{ _mtx };
                    const auto& known = _state.dropFiles;
                    if (const auto it = std::find_if(known.begin(), known.end(), [&path](const DropFile& x) { return x.path == path; }); it != known.end())
                    {
                        f = *it;
                    }
                }
                f.path = path;
                f.eyes = std::exchange(first, false); // a part is one message, or an album, which wears one mark
                files.push_back(std::move(f));
            }
        }
        if (files.empty())
        {
            return;
        }
        for (const auto& f : files)
        {
            if (f.eyes)
            {
                _react(f.messageId, kVoiceHeardMark); // 👀 again instead of the prompt's 🤝: it waits for the user
            }
        }
        _dropPutWaiting(threadId, sessionId, files, words, {}, false);
        {
            std::lock_guard lk{ _mtx };
            _tickRequested = true; // the notice says so now, not a period later
        }
        _tickCv.notify_all();
        _log(L"[msg] " + ShortId(sessionId) + L" " + std::to_wstring(files.size()) + L" linked file(s) lost the words they were sent with: they wait for others");
        LogNav(L"remote telegram file " + ShortId(sessionId) + L" -> waits again files=" + std::to_wstring(files.size()));
    }

    bool MessagingService::_dropEdited(const json::Value& msg, const DroppedFile& file, const std::wstring& sessionId, int64_t threadId)
    {
        const int64_t messageId = msg.I64At(L"message_id", 0);
        const DropCaption caption = ReadDropCaption(msg.StrAt(L"caption"));
        const bool prompt = caption.kind == DropCaptionKind::Prompt || caption.kind == DropCaptionKind::Steer;
        bool otherFile = false;
        const auto same = [&](const DropFile& f) {
            if (f.messageId != messageId)
            {
                return false;
            }
            otherFile = otherFile || (!f.uniqueId.empty() && !file.uniqueId.empty() && f.uniqueId != file.uniqueId);
            return true;
        };
        bool taking = false; // still being downloaded: the new words go with it when it is in
        {
            std::lock_guard lk{ _voiceMtx };
            if (const auto lane = _voiceLanes.find(threadId); lane != _voiceLanes.end())
            {
                for (auto& item : lane->second)
                {
                    if (!item.drop || !std::any_of(item.drop->items.begin(), item.drop->items.end(), [&](const DropItem& x) { return same(x.file); }))
                    {
                        continue;
                    }
                    taking = true;
                    DropBatch& b = *item.drop;
                    if (!otherFile && caption.kind != DropCaptionKind::Refused && (b.words.empty() || b.message.I64At(L"message_id", 0) == messageId))
                    {
                        b.words = caption.words;
                        b.steer = caption.kind == DropCaptionKind::Steer;
                        b.message = msg;
                    }
                }
            }
        }
        bool waits = false; // it waits for the user's words: the new caption is them
        bool asked = false; // it has words and waits for the user's OK to go without a file that could not be taken: an edit is no OK
        {
            std::lock_guard lk{ _mtx };
            if (const auto w = _state.waitingDrops.find(threadId); w != _state.waitingDrops.end())
            {
                waits = std::any_of(w->second.files.begin(), w->second.files.end(), same);
                asked = waits && !w->second.words.empty();
                if (asked && prompt && !otherFile)
                {
                    w->second.words = caption.words;
                    _stateDirty = true;
                }
            }
            for (const auto& f : _state.dropFiles)
            {
                same(f); // a file sent since: only whether the edit brought another one
            }
        }
        if (otherFile)
        {
            _reply(threadId, L"\U0001F4CE An edit cannot change a file that is here already, so nothing changed: send the new file as a new message.", false, json::Value{}, messageId);
            LogNav(L"remote telegram file " + ShortId(sessionId) + L" edited -> refused:other-file");
            return true;
        }
        if ((taking || waits) && caption.kind == DropCaptionKind::Refused)
        {
            _reply(threadId, DropCommandCaptionHtml(caption.name), false, json::Value{}, messageId);
            return true;
        }
        if (taking || !waits || asked || !prompt)
        {
            return taking || waits; // a file that was sent, or waits in the queue: its caption is read as any edited message's text
        }
        const auto w = _takeWaitingDrop(threadId, false);
        if (!w)
        {
            return false; // sent meanwhile (a tap, a message)
        }
        json::Value said = msg;
        said.Set(L"text", json::Value::MkStr((caption.kind == DropCaptionKind::Steer ? L"/steer " : L"") + AddDropMentions(caption.words, DropPathsOf(w->files))));
        said.Set(std::wstring{ kDropMessageKey }, json::Value::MkBool(true));
        said.Set(L"am_voice_live", json::Value::MkBool(true)); // the edit is live, however old the message is
        _handleTopicMessage(sessionId, said, threadId);
        return true;
    }

    void MessagingService::_dropInMainView(const json::Value& msg)
    {
        const std::wstring album = msg.StrAt(L"media_group_id");
        if (album.empty())
        {
            _openNewSessionThread(L"", msg, 0, true);
            return;
        }
        _dropGatherAlbum(album, 0, msg); // _dropTick opens the thread once no more items came
    }

    void MessagingService::_dropGatherAlbum(const std::wstring& album, int64_t threadId, const json::Value& msg)
    {
        std::lock_guard lk{ _voiceMtx };
        auto it = std::find_if(_dropGathered.begin(), _dropGathered.end(), [&](const GatheredAlbum& a) { return a.threadId == threadId && a.album == album; });
        if (it == _dropGathered.end())
        {
            it = _dropGathered.insert(_dropGathered.end(), GatheredAlbum{ album, threadId, {}, 0 });
        }
        it->messages.push_back(msg);
        it->closeAtMs = UptimeMs() + kDropAlbumQuietMs;
    }

    void MessagingService::_dropInVoiceText(const json::Value& msg, int64_t threadId, bool fromLane)
    {
        json::Value own = msg;
        if (const int64_t note = msg.Find(kVoiceTextRepliedToKey) ? 0 : _voiceTextRepliedTo(msg, threadId); note > 0)
        {
            own.Set(std::wstring{ kVoiceTextRepliedToKey }, json::Value::MkNum(static_cast<double>(note)));
        }
        if (!fromLane && _holdInLane(own, {}, threadId, false, false))
        {
            return; // behind a voice note that is still being transcribed: it may reply to that very note, whose text is not there yet
        }
        if (const std::wstring album = msg.StrAt(L"media_group_id"); !album.empty())
        {
            _dropGatherAlbum(album, threadId, own);
            return;
        }
        _takeVoiceTextFiles({ own }, threadId);
    }

    // ===== the drop thread =================================================================================================

    void MessagingService::_dropLoop() noexcept
    {
        _dropSweepCopies();
        for (;;)
        {
            std::shared_ptr<DropBatch> batch; // outside the try: whatever fails below, its file must settle, or the lane waits for good
            size_t index = 0;
            std::wstring why = L"an exception (see hooks.log)";
            try
            {
                DropFile file;
                bool ready = false;
                {
                    std::unique_lock lk{ _voiceMtx };
                    for (;;)
                    {
                        if (_voiceStopping)
                        {
                            return;
                        }
                        const int64_t now = UptimeMs();
                        int64_t next = 0; // when the next album closes
                        for (auto it = _dropBatches.begin(); it != _dropBatches.end();)
                        {
                            DropBatch& b = **it;
                            const auto want = std::find_if(b.items.begin(), b.items.end(), [](const DropItem& x) { return !x.settled; });
                            if (want != b.items.end())
                            {
                                batch = *it;
                                index = static_cast<size_t>(std::distance(b.items.begin(), want));
                                file = want->file;
                                break;
                            }
                            if (now >= b.closeAtMs)
                            {
                                b.ready = true;
                                ready = true;
                                it = _dropBatches.erase(it);
                                continue;
                            }
                            next = next == 0 ? b.closeAtMs : (std::min)(next, b.closeAtMs);
                            ++it;
                        }
                        if (batch || ready)
                        {
                            break;
                        }
                        if (next == 0)
                        {
                            _dropCv.wait(lk);
                        }
                        else
                        {
                            _dropCv.wait_for(lk, std::chrono::milliseconds(next - now));
                        }
                    }
                }
                if (ready)
                {
                    {
                        std::lock_guard lk{ _mtx };
                        _tickRequested = true;
                    }
                    _tickCv.notify_all(); // the tick reads it now, not at the end of its period
                }
                if (!batch)
                {
                    continue;
                }
                const int64_t startedMs = UptimeMs();
                std::string bytes;
                why = _dropFetch(file.fileId, kDropTries, bytes);
                if (why.empty())
                {
                    why = SaveDropCopy(file.path, bytes);
                }
                if (why.empty())
                {
                    std::lock_guard lk{ _mtx };
                    file.eyes = false; // only a waiting file's mark counts, and its record says that itself
                    RememberDropFile(_state.dropFiles, file);
                    _stateDirty = true;
                }
                _log(L"[msg] file message " + std::to_wstring(file.messageId) + (why.empty() ? L" downloaded (" + std::to_wstring(bytes.size() / 1024) + L" KB, " : L" not taken: " + why + L" (") +
                     std::to_wstring(UptimeMs() - startedMs) + L" ms)");
            }
            catch (...)
            {
                // Rule #18. Recovery: this file counts as not taken (`why` above), the user is told, and the next one goes on.
                LogSwallowedException(L"MessagingService::_dropLoop");
            }
            if (batch)
            {
                std::lock_guard lk{ _voiceMtx };
                batch->items[index].settled = true; // items are only ever appended: the index still names this file
                batch->items[index].why.swap(why);
            }
        }
    }

    std::wstring MessagingService::_dropFetch(const std::wstring& fileId, int tries, std::string& bytes) noexcept
    {
        try
        {
            std::wstring why;
            for (int attempt = 1; attempt <= tries; ++attempt)
            {
                if (_stop.load() || !_api)
                {
                    return L"the bot was stopping";
                }
                {
                    std::lock_guard lk{ _mtx };
                    if (FloodParkedUntil(_floodParking, L"getFile", UptimeMs()) > 0)
                    {
                        return L"Telegram asked the bot to slow down";
                    }
                }
                auto params = json::Value::MkObj();
                params.Set(L"file_id", json::Value::MkStr(fileId));
                const TgResult named = _api->Call(L"getFile", params, 15000);
                const std::wstring remote = named.ok ? named.result.StrAt(L"file_path") : std::wstring{};
                int64_t waitMs = 1500ll * attempt;
                if (!remote.empty())
                {
                    const TgResult got = _api->DownloadFile(remote, kDropMaxBytes, bytes, 60000);
                    const int64_t size = named.result.I64At(L"file_size", 0);
                    if (got.ok && !bytes.empty() && (size <= 0 || size == static_cast<int64_t>(bytes.size())))
                    {
                        return {};
                    }
                    // The client's own words mostly start that way already ("the download broke off after 5 of 9 bytes").
                    why = got.description.rfind(L"the download", 0) == 0 ? got.description : L"the download failed" + (got.description.empty() ? std::wstring{} : L" (" + got.description + L")");
                }
                else
                {
                    why = L"Telegram did not give the file" + (named.description.empty() ? std::wstring{} : L" (" + named.description + L")");
                    const bool passing = named.transportFailed || named.httpStatus >= 500 || (named.httpStatus == 429 && named.retryAfterSec <= 20);
                    if (!passing)
                    {
                        break; // a refusal: asking again would get it again
                    }
                    waitMs = (std::max)(waitMs, 1000ll * named.retryAfterSec);
                }
                if (attempt < tries)
                {
                    std::unique_lock lk{ _voiceMtx };
                    _dropCv.wait_for(lk, std::chrono::milliseconds(waitMs), [this] { return _voiceStopping; });
                }
            }
            bytes.clear();
            return why;
        }
        catch (...)
        {
            // Rule #18. Recovery: the file counts as not taken and the user is told so.
            LogSwallowedException(L"MessagingService::_dropFetch");
            return L"an exception (see hooks.log)";
        }
    }

    void MessagingService::_dropSweepCopies() noexcept
    {
        try
        {
            const std::wstring root = DropRootFolder();
            const DWORD rootAttributes = root.empty() ? INVALID_FILE_ATTRIBUTES : ::GetFileAttributesW(root.c_str());
            if (rootAttributes == INVALID_FILE_ATTRIBUTES || (rootAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
            {
                return; // nothing was ever dropped here — or the folder leads somewhere else, where nothing is ours to delete
            }
            const int64_t bootMs = WallMs() - UptimeMs();
            const auto each = [](const std::wstring& pattern, const auto& visit) {
                WIN32_FIND_DATAW found{};
                const HANDLE search = ::FindFirstFileW(pattern.c_str(), &found);
                if (search == INVALID_HANDLE_VALUE)
                {
                    return;
                }
                do
                {
                    if ((found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) // never through a link
                    {
                        visit(found);
                    }
                } while (::FindNextFileW(search, &found));
                ::FindClose(search);
            };
            size_t deleted = 0;
            // Every profile's folder, not this one's alone: a copy from before the restart is nobody's any more, and an install that is gone
            // would leave its own for good. Only folders named like a tag, and only the files right in them.
            each(root + L"\\*", [&](const WIN32_FIND_DATAW& folder) {
                const std::wstring_view tag{ folder.cFileName };
                if ((folder.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 || tag.size() != 4 || tag.find_first_not_of(L"0123456789abcdef") != std::wstring_view::npos)
                {
                    return;
                }
                const std::wstring dir = root + L"\\" + std::wstring{ tag };
                each(dir + L"\\*", [&](const WIN32_FIND_DATAW& copy) {
                    ULARGE_INTEGER t{};
                    t.LowPart = copy.ftLastWriteTime.dwLowDateTime;
                    t.HighPart = copy.ftLastWriteTime.dwHighDateTime;
                    const int64_t writtenMs = static_cast<int64_t>(t.QuadPart / 10000) - 11644473600000ll; // FILETIME (1601, 100 ns) → Unix ms
                    if ((copy.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && DropCopyIsFromBeforeBoot(writtenMs, bootMs) &&
                        ::DeleteFileW((dir + L"\\" + copy.cFileName).c_str()))
                    {
                        ++deleted;
                    }
                });
                ::RemoveDirectoryW(dir.c_str()); // succeeds only once it is empty; made again by the next file
            });
            if (deleted > 0)
            {
                _log(L"[msg] files: " + std::to_wstring(deleted) + L" temporary copies from before the PC's restart deleted");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the old copies stay until the next start (they are in TEMP).
            LogSwallowedException(L"MessagingService::_dropSweepCopies");
        }
    }

    // ===== the tick: what a downloaded file becomes ========================================================================

    void MessagingService::_dropDeliver(int64_t threadId, VoiceLaneItem& item) noexcept
    {
        try
        {
            const DropBatch& b = *item.drop; // ready: the drop thread is done with it, and the lane no longer holds it for an edit
            const int64_t first = b.items.front().file.messageId;
            const int64_t source = b.message.I64At(L"message_id", 0);
            std::vector<DropFile> in;
            std::vector<std::wstring> failed;
            std::vector<int64_t> ids;
            for (const auto& x : b.items)
            {
                ids.push_back(x.file.messageId);
                if (x.why.empty())
                {
                    in.push_back(x.file);
                }
                else
                {
                    failed.push_back(DropShownName(x.file.name) + L": " + x.why);
                }
            }
            const bool waits = !in.empty() && (!failed.empty() || (b.words.empty() && !b.steer));
            if (!waits)
            {
                _dropForgetPending(ids); // a waiting file is forgotten here only once it is among the waiting ones: a voice note asks both
            }
            {
                std::lock_guard lk{ _mtx };
                for (const int64_t id : ids)
                {
                    if (id != source)
                    {
                        _voiceEchoNotes[id] = source; // a ❌ or ➕ REPLY to any picture of the album means its prompt (§21.57.7)
                    }
                }
                while (_voiceEchoNotes.size() > kVoiceEchoNotesMax)
                {
                    _voiceEchoNotes.erase(_voiceEchoNotes.begin());
                }
            }
            if (in.empty())
            {
                _react(first, L"");
                _reply(threadId, DropFailedHtml(failed), false, json::Value{}, source);
                LogNav(L"remote telegram file " + ShortId(item.sessionId) + L" -> failed");
                return;
            }
            if (waits)
            {
                // For the user's words, or — some of it could not be taken — for their OK to send the rest. _dropTick says so.
                if (!b.items.front().why.empty())
                {
                    _react(first, L""); // the 👀 is on the album's first message, and that one is not among the waiting files
                }
                _dropPutWaiting(threadId, item.sessionId, in, b.words, failed, b.late);
                _dropForgetPending(ids);
                LogNav(L"remote telegram file " + ShortId(item.sessionId) + L" -> waits files=" + std::to_wstring(in.size()) + (failed.empty() ? L"" : L" not-taken=" + std::to_wstring(failed.size())));
                return;
            }
            if (first != source)
            {
                _react(first, L""); // the 👀 sits on the album's first item; the prompt's own reactions go to the one with the words
            }
            // The message, read as the text it stands for: every rule of a typed one applies but the three no file can be (kDropMessageKey).
            json::Value said = b.message;
            said.Set(L"text", json::Value::MkStr((b.steer ? L"/steer " : L"") + AddDropMentions(b.words, DropPathsOf(in))));
            said.Set(std::wstring{ kDropMessageKey }, json::Value::MkBool(true));
            if (item.liveAtArrival)
            {
                said.Set(L"am_voice_live", json::Value::MkBool(true)); // judged when it ARRIVED (_dropTake)
            }
            _handleTopicMessage(item.sessionId, said, threadId, item.held);
            LogNav(L"remote telegram file " + ShortId(item.sessionId) + L" -> read files=" + std::to_wstring(in.size()));
        }
        catch (...)
        {
            // Rule #18. Recovery: this message is not read (logged); its 👀 stays, and the user can send it again.
            LogSwallowedException(L"MessagingService::_dropDeliver");
        }
    }

    void MessagingService::_dropResume()
    {
        const auto lastRuns = [this](const json::Value& p) { return p.I64At(L"run", 0) != _startedMs; };
        std::vector<json::Value> cut;
        {
            // The LAST run's records only: a file sent since this start is being downloaded now, and taken here it would go twice.
            std::lock_guard lk{ _mtx };
            std::copy_if(_state.pendingDrops.begin(), _state.pendingDrops.end(), std::back_inserter(cut), lastRuns);
        }
        size_t waiting = 0;
        for (const auto& p : cut)
        {
            const int64_t thread = p.I64At(L"thread", 0);
            const std::wstring owner = _sessionOfThread(thread);
            const auto s = owner.empty() ? std::nullopt : _session(owner);
            if (_startupHoldOpen && !(s && s->live))
            {
                ++waiting; // its window has not brought the tab back yet: a later tick, or the hold's end, takes it
                continue;
            }
            const json::Value* m = p.Find(L"message");
            const int64_t messageId = m ? m->I64At(L"message_id", 0) : 0;
            {
                std::lock_guard lk{ _mtx };
                auto& pending = _state.pendingDrops;
                const auto same = [&](const json::Value& x) {
                    const json::Value* y = x.Find(L"message");
                    return lastRuns(x) && x.I64At(L"thread", 0) == thread && (y ? y->I64At(L"message_id", 0) : 0) == messageId;
                };
                pending.erase(std::remove_if(pending.begin(), pending.end(), same), pending.end()); // _dropTake records it anew
                _stateDirty = true;
            }
            if (m && !owner.empty())
            {
                _log(L"[msg] " + ShortId(owner) + L" file message " + std::to_wstring(messageId) + L" is taken again: the last stop cut its download off");
                _dropTake(*m, owner, thread, false, false, true); // read as a live message; a session closed for good answers that itself
            }
        }
        _dropResumed = waiting == 0;
    }

    void MessagingService::_dropTick() noexcept
    {
        try
        {
            if (!_dropResumed)
            {
                _dropResume();
            }

            // The gathered albums that are complete, and the topics whose lane still holds something (no notice before it is read).
            std::vector<GatheredAlbum> albums;
            std::unordered_set<int64_t> busy;
            {
                std::lock_guard lk{ _voiceMtx };
                const int64_t now = UptimeMs();
                for (auto it = _dropGathered.begin(); it != _dropGathered.end();)
                {
                    if (now < it->closeAtMs)
                    {
                        ++it;
                        continue;
                    }
                    albums.push_back(std::move(*it));
                    it = _dropGathered.erase(it);
                }
                for (const auto& [thread, lane] : _voiceLanes)
                {
                    if (!lane.empty())
                    {
                        busy.insert(thread);
                    }
                }
            }
            for (const auto& a : albums)
            {
                if (a.threadId != 0)
                {
                    _takeVoiceTextFiles(a.messages, a.threadId);
                    continue;
                }
                _openNewSessionThread(L"", a.messages.front(), 0, true, { a.messages.begin() + 1, a.messages.end() });
            }

            // Files whose topic is gone: closed with its tab, they go with it — or made again (/recreate, a topic the user deleted while its
            // session runs), they follow it there.
            std::vector<std::pair<int64_t, std::wstring>> astray; // (the gone thread, its session)
            {
                std::lock_guard lk{ _mtx };
                for (auto& [thread, w] : _state.waitingDrops)
                {
                    const auto topic = std::find_if(_state.topics.begin(), _state.topics.end(), [threadId = thread](const auto& t) { return t.second.threadId == threadId; });
                    if (topic == _state.topics.end())
                    {
                        astray.emplace_back(thread, w.sessionId);
                    }
                    else if (w.sessionId != topic->first)
                    {
                        w.sessionId = topic->first; // a /clear in the tab: the topic, and its files, follow the tab's new conversation
                        _stateDirty = true;
                    }
                }
            }
            for (const auto& [thread, id] : astray)
            {
                if (_startupHoldOpen)
                {
                    break; // the windows are not back yet, and every session reads closed until they are
                }
                const auto s = _session(id); // the registry's lock: never under `_mtx`
                std::lock_guard lk{ _mtx };
                if (!s || !s->live)
                {
                    _state.waitingDrops.erase(thread);
                    _stateDirty = true;
                }
                else if (const auto topic = _state.topics.find(id); topic != _state.topics.end() && topic->second.threadId > 0)
                {
                    MoveWaitingDrop(_state.waitingDrops, thread, topic->second.threadId, ++_dropSerial);
                    _stateDirty = true;
                }
                // else: its new topic is not made yet; the files wait for it
            }

            struct Notice
            {
                int64_t threadId;
                uint64_t serial;
                std::wstring html;
                std::vector<std::vector<std::pair<std::wstring, std::wstring>>> buttons;
                int64_t oldId; // the notice it replaces: below the newest file is where the user looks
                int64_t oldAtMs;
                int64_t replyTo;
            };
            std::vector<Notice> notices;
            {
                std::lock_guard lk{ _mtx };
                for (auto& [thread, w] : _state.waitingDrops)
                {
                    const bool gone = std::any_of(astray.begin(), astray.end(), [threadId = thread](const auto& a) { return a.first == threadId; });
                    if (!w.noticeDue || w.noticeId < 0 || gone || busy.count(thread) > 0)
                    {
                        continue; // nothing new to say, a notice on its way, no topic to say it in yet, or a file of it still comes
                    }
                    if (w.serial == 0)
                    {
                        w.serial = ++_dropSerial; // read back from the state file
                    }
                    notices.push_back(Notice{ thread, w.serial, DropNoticeHtml(w), DropNoticeButtons(w), w.noticeId, w.noticeAtMs, w.files.back().messageId });
                    w.noticeDue = false;
                    w.failed.clear();
                    w.late = false;
                    w.noticeId = -1;
                    _stateDirty = true;
                }
            }
            for (auto& n : notices)
            {
                _endDropNotice(n.oldId, n.oldAtMs);
                auto self = weak_from_this();
                _sendText(
                    n.threadId,
                    n.html,
                    true,
                    SendPriority::Final,
                    L"",
                    _buttons(n.buttons),
                    [self, threadId = n.threadId, serial = n.serial](const TgResult& r) {
                        const auto me = self.lock();
                        if (!me)
                        {
                            return;
                        }
                        const int64_t id = r.ok ? r.result.I64At(L"message_id", 0) : 0;
                        bool stale = id > 0;
                        {
                            std::lock_guard lk{ me->_mtx };
                            const auto it = me->_state.waitingDrops.find(threadId);
                            if (it != me->_state.waitingDrops.end() && it->second.serial == serial && it->second.noticeId == -1)
                            {
                                it->second.noticeId = id; // 0 = refused: the files wait without a notice, and the next one is tried when they change
                                it->second.noticeAtMs = WallMs();
                                me->_stateDirty = true;
                                stale = false;
                            }
                        }
                        if (stale)
                        {
                            me->_deleteChatMessage(id, SendPriority::Final, {}); // the files went while the notice was on its way
                        }
                    },
                    n.replyTo);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: what was due stays due for the next tick.
            LogSwallowedException(L"MessagingService::_dropTick");
        }
    }

    // ===== the files that wait for the user's words ========================================================================

    bool MessagingService::_dropHoldsTopicLocked(int64_t threadId) const
    {
        return _state.waitingDrops.count(threadId) > 0 ||
               std::any_of(_state.pendingDrops.begin(), _state.pendingDrops.end(), [threadId](const json::Value& p) { return p.I64At(L"thread", 0) == threadId; });
    }

    void MessagingService::_endDropNotice(int64_t noticeId, int64_t postedMs)
    {
        if (noticeId <= 0)
        {
            return;
        }
        if (WallMs() - postedMs < kTicketDeleteMaxAgeMs)
        {
            _deleteChatMessage(noticeId, SendPriority::Final, {});
            return;
        }
        _editText(noticeId, L"\U0001F4CE These files no longer wait here.", SendPriority::Final, {}, json::Value{});
    }

    std::optional<WaitingDrop> MessagingService::_takeWaitingDrop(int64_t threadId, bool wordless)
    {
        WaitingDrop w;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.waitingDrops.find(threadId);
            if (it == _state.waitingDrops.end() || (wordless && !it->second.words.empty()))
            {
                return std::nullopt;
            }
            w = std::move(it->second);
            _state.waitingDrops.erase(it);
            _stateDirty = true;
        }
        _endDropNotice(w.noticeId, w.noticeAtMs);
        for (const auto& f : w.files)
        {
            if (f.eyes)
            {
                _react(f.messageId, L"");
            }
        }
        return w;
    }

    std::optional<std::wstring> MessagingService::_joinWaitingDrop(const std::wstring& text, int64_t threadId)
    {
        {
            std::lock_guard lk{ _mtx };
            if (_state.waitingDrops.empty() || _state.waitingDrops.count(threadId) == 0)
            {
                return std::nullopt; // the common case, for one lookup
            }
        }
        const RemoteCommand cmd = ParseRemoteCommand(text);
        const bool steer = cmd.kind == RemoteKind::AgentmasterCommand && cmd.name == kSteerCommand;
        if (!steer && (cmd.kind != RemoteKind::Text || cmd.text.empty()))
        {
            return std::nullopt; // a command passes by: it takes no file, and the files keep waiting
        }
        const auto w = _takeWaitingDrop(threadId, true);
        if (!w)
        {
            return std::nullopt;
        }
        LogNav(L"remote telegram file thread=" + std::to_wstring(threadId) + L" -> joined files=" + std::to_wstring(w->files.size()));
        return (steer ? L"/steer " : L"") + AddDropMentions(steer ? cmd.args : cmd.text, DropPathsOf(w->files));
    }

    std::wstring MessagingService::_onDropTap(const std::wstring& data, int64_t threadId, int64_t messageId)
    {
        const bool send = data == kDropCallbackSend;
        const std::wstring sessionId = _sessionOfThread(threadId);
        if (send)
        {
            const auto s = _session(sessionId);
            if (!s || !s->live)
            {
                return L"This session is closed: the files wait here until it is open again.";
            }
        }
        auto w = _takeWaitingDrop(threadId, false);
        if (!w)
        {
            _deleteChatMessage(messageId, SendPriority::Final, {}); // a notice whose files are gone: nothing on it works any more
            return L"These files were sent or dropped already.";
        }
        if (!send)
        {
            {
                std::lock_guard lk{ _mtx };
                auto& known = _state.dropFiles;
                known.erase(std::remove_if(known.begin(), known.end(),
                                           [&](const DropFile& f) { return std::any_of(w->files.begin(), w->files.end(), [&](const DropFile& x) { return x.path == f.path; }); }),
                            known.end());
            }
            for (const auto& f : w->files)
            {
                ::DeleteFileW(f.path.c_str()); // the bot's own copy; the user's message keeps the file
            }
            LogNav(L"remote telegram file " + ShortId(sessionId) + L" dropped files=" + std::to_wstring(w->files.size()));
            return L"\U0001F5D1 Dropped.";
        }
        if (_queueRemotePrompt(sessionId, AddDropMentions(w->words, DropPathsOf(w->files)), w->files.front().messageId, threadId, false))
        {
            LogNav(L"remote telegram file " + ShortId(sessionId) + L" sent alone files=" + std::to_wstring(w->files.size()));
            return L"\x25B6 Queued.";
        }
        // The session closed between the look above and now (the topic says so): the files go on waiting.
        std::lock_guard lk{ _mtx };
        w->noticeId = 0;
        w->noticeDue = true;
        _state.waitingDrops.emplace(threadId, std::move(*w));
        _stateDirty = true;
        return {};
    }

    void MessagingService::_dropFetchMissing(const std::wstring& sessionId, const QueuedPrompt& prompt)
    {
        std::vector<std::wstring> lost;
        for (const auto& m : FindDropMentions(prompt.text))
        {
            if (::GetFileAttributesW(m.path.c_str()) != INVALID_FILE_ATTRIBUTES)
            {
                continue; // there: the usual case
            }
            std::wstring fileId;
            {
                std::lock_guard lk{ _mtx };
                const auto& known = _state.dropFiles;
                if (const auto it = std::find_if(known.begin(), known.end(), [&](const DropFile& f) { return f.path == m.path; }); it != known.end())
                {
                    fileId = it->fileId;
                }
            }
            std::string bytes;
            // One try: this is the scheduler's thread, and every session's queue waits for it.
            std::wstring why = fileId.empty() ? std::wstring{ L"the bot no longer remembers it" } : _dropFetch(fileId, 1, bytes);
            if (why.empty())
            {
                why = SaveDropCopy(m.path, bytes);
            }
            _log(L"[msg] " + ShortId(sessionId) + L" the temporary copy of " + DropNameOfPath(m.path) + L" was gone before its prompt went; " +
                 (why.empty() ? std::wstring{ L"downloaded again" } : L"not downloaded again: " + why));
            if (!why.empty())
            {
                lost.push_back(DropNameOfPath(m.path) + L": " + why);
            }
        }
        if (lost.empty())
        {
            return;
        }
        std::wstring html = L"\U0001F4CE The PC no longer has a file of this prompt, and it could not be downloaded again:";
        for (const auto& l : lost)
        {
            html += L"\n" + TgEscapeHtml(l);
        }
        if (const int64_t thread = _threadOf(sessionId); thread > 0)
        {
            _reply(thread, html + L"\nThe prompt goes without it: send the file again.", false, json::Value{}, TopicMessageIdOf(prompt));
        }
    }
}
