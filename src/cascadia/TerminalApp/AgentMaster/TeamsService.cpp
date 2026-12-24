// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TeamsService (see TeamsService.h): the bot-less Teams connector's threads, outbox, router, state and legend.

#include "TeamsService.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h> // the transcript reads (shared read, write and delete: claude appends while they run)

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime> // localtime_s: the clock words the owner reads
#include <cwchar> // swprintf_s
#include <filesystem>
#include <iterator> // std::next: the questions pass keeps or erases as it walks a set
#include <set>
#include <unordered_map> // the window step's facts per tab (Msg::BuildNewThreadWindowPlan)

#include "AiSessionTitle.h" // AiTitle::NormalizeAiRetitleWish, AiTitlesSameName: /retitle's wish, and an AI answer that only repeats the title (§15.12)
#include "ApiErrorRewind.h" // AssessForkContinuation: whether a fork from Teams asks "interrupted or uninterrupted?" (§8 🔀)
#include "ClaudeInvisibleChars.h" // NormalizePromptTextForCompare: a prompt from Teams known again in its transcript echo
#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException, ResolveClaudeTranscriptPath, LookupClaudeTranscriptPath, ResolveClaudeDisplayTranscript, NewSessionId
#include "ClaudeStatus.h" // SharedClaudeStatusProbe, ReadClaudeTranscriptStatusFile: 📊 and /status
#include "ConversationHold.h" // the conversation hold's HELD file (OBSERVER.md §22): the raw Enter key is never written into a waiting gate (§15.9)
#include "ConversationImage.h" // RenderConversationImages: 📜 and /allscreen, the whole conversation as pictures
#include "FolderProbe.h" // SharedFolderProber: a new session's folders, checked with a bounded wait (§9.1, Telegram's §21.17.4)
#include "HooksBridge.h" // AskRegistry, AskEntryInfo, kAskConnectorTeams: Claude's questions answered from Teams (§15.12)
#include "ProcessInspect.h" // ProcessAlive: a HELD file whose gate process is gone waits for nothing
#include "MessagingStatus.h" // BuildClaudeStatusReport: the status report's layout, Telegram's
#include "Scheduler.h" // RequestAdvance, kAnswersQuestionOk: a prompt from Teams is sent like a Telegram topic's
#include "ScreenImage.h" // RenderScreenSnapshotPng: 🖼️'s picture
#include "ScreenSnapshot.h" // ParseScreenSnapshot: the window's styled screen read
#include "TranscriptStore.h" // ReadSessionPresenceForPid: the status report's heartbeat; CollectMachineTempRoots: a new session's step leaves them out
#include "TranscriptWatcher.h" // ProcessTranscriptStamp: the live mirror asks a transcript only when the watch saw it change (§15.11)
#include "Persistence.h" // LoadDirColorIndex, ResolveSessionColorHex
#include "SessionRegistry.h" // SharedLiveForScan, SharedLiveForCards: the threads' and the board's sessions, shared lean records (§15.11); Ids, HeadlinesOf: a lost store's cards looked up
#include "SessionStore.h" // GetSessionNoteIn, SetSessionNoteIn, NormalizeSessionNote, SessionNotesEpoch: the session's note on its card, and /note (§15.12)
#include "SessionTitler.h" // RequestAiRetitle: /retitle's default way to the titler (§15.12)
#include "SideQuestion.h" // AskSideQuestion, the btw thread's file, SideQuestionCacheLikelyWarm: /btw (§15.12)
#include "StateBackups.h" // StateBackups::CurrentWriter: this build's writer stamp on the stored document (PERSISTENCE.md §17)

namespace Agentmaster::Teams
{
    namespace
    {
        /// <summary>The state is saved at most this often (a burst of changes is one write).</summary>
        constexpr int64_t kStateSaveGapMs = 2000;
        /// <summary>The head's lists and the closed sessions' rows are pruned this often.</summary>
        constexpr int64_t kPruneGapMs = 3'600'000;
        /// <summary>A state store that cannot be used now is tried again this often (TEAMS_CHANNEL.md §15.11); nothing of the channel is done meanwhile.</summary>
        constexpr int64_t kStoreRetryMs = 60'000;
        /// <summary>
        /// The most posts this run remembers as Agentmaster's own outside the session threads (TeamsService::_runOwnPosts):
        /// the roots it posted and its replies under the legend, in the Search thread and under the owner's new posts.
        /// </summary>
        constexpr size_t kRunOwnPostsMax = 1024;
        /// <summary>A failed legend post is tried again after this long.</summary>
        constexpr int64_t kLegendRetryMs = 60'000;
        /// <summary>The fleet board is built at most this often (it reads the registry and the folder colors).</summary>
        constexpr int64_t kLegendBuildGapMs = 5000;
        /// <summary>A write that keeps failing with a retryable answer is given up after this many attempts (~2 minutes).</summary>
        constexpr int kMaxSendAttempts = 8;
        /// <summary>A content write no token can make now waits this long in its lane before it is tried again.</summary>
        constexpr int64_t kNoTokenWaitMs = 30'000;
        /// <summary>The threads' step runs at most this often (a registry snapshot and a file stat per thread).</summary>
        constexpr int64_t kThreadsStepGapMs = 2000;
        /// <summary>A failed root post (a new thread) is tried again after this long.</summary>
        constexpr int64_t kRootRetryMs = 60'000;
        /// <summary>A session whose transcript is not found yet is looked for again after this long.</summary>
        constexpr int64_t kResolveGapMs = 10'000;
        /// <summary>The live mirror reads at most this much of a transcript per pass (a longer line grows the read, below).</summary>
        constexpr int64_t kLiveReadBytes = 1024 * 1024;
        /// <summary>A history window's first size; a window with no complete line grows ×4 up to kWindowMaxBytes.</summary>
        constexpr int64_t kHistoryWindowBytes = 1024 * 1024;
        /// <summary>The largest window: one line longer than this (a pasted image can make a line megabytes long) is skipped.</summary>
        constexpr int64_t kWindowMaxBytes = 64LL * 1024 * 1024;
        /// <summary>The folder colors are read again at most this often.</summary>
        constexpr int64_t kDirColorsGapMs = 30'000;
        /// <summary>One poll reads at most this many delta pages; a longer first sync goes on at the next poll from the saved link.</summary>
        constexpr int kMaxDeltaPagesPerPoll = 20;
        /// <summary>A second Esc for one session within this long is refused: two Esc in a row open Claude Code's Rewind menu.</summary>
        constexpr int64_t kEscGapMs = 3000;
        /// <summary>
        /// The most conversations this connector draws at once (📜): a long transcript holds hundreds of MB while it is read and
        /// drawn (a 95 MB one peaked at ~315 MB of commit, MESSAGING.md §21.39). The Telegram bot keeps its own one.
        /// </summary>
        constexpr int kAllScreenMaxRenders = 1;
        /// <summary>The channel's kind is asked again after this long when a call got no answer (TEAMS_CHANNEL.md §15.4).</summary>
        constexpr int64_t kKindRetryMs = 15'000;
        /// <summary>While a start waits for a source that may read the channel's kind (kKindWaitForSourceMs), the sources are looked at again this often.</summary>
        constexpr int64_t kKindSourceRecheckMs = 2'000;
        /// <summary>
        /// A silent install reads the legend's newest lease again this often (§15.3): one read, so that it works again by
        /// itself when the lease that silenced it is gone.
        /// </summary>
        constexpr int64_t kSilentRecheckMs = 5 * 60'000;
        /// <summary>The poll looks again this soon while the start's checks have not said whether this install may read.</summary>
        constexpr int64_t kPollNotReadyMs = 2'000;
        /// <summary>
        /// How long the end of a write into a thread is remembered (TeamsService::_threadWriteEndedMs, §15.8). It only has
        /// to outlast the slowest pace between two polls (a minute); an hour is past any doubt.
        /// </summary>
        constexpr int64_t kThreadWriteKeepMs = 3'600'000;
        /// <summary>
        /// The most posts whose answers came that the run remembers by id (TeamsService::_answeredPostMs, §15.10). At the
        /// bound the entries older than kAnsweredPostKeepMs leave: writes go out 1.2 s apart, so fewer than this many
        /// posts are younger than that.
        /// </summary>
        constexpr size_t kAnsweredPostsMax = 512;
        /// <summary>
        /// How long an answered post is remembered by id. A look for a lost post only asks about messages written since
        /// that post's first try, and a write's retries end about two minutes after it (kMaxSendAttempts back-offs).
        /// </summary>
        constexpr int64_t kAnsweredPostKeepMs = 10 * 60'000;
        /// <summary>
        /// How many pages of the channel's newest roots a look for a lost ROOT post reads (50 roots a page, the threads
        /// that changed last first): the second page only when the first does not hold the post. A reply is looked for on
        /// one page of its thread's newest replies: nothing but this install's own posts, which wait behind it in their
        /// lane, and the owner's replies can come after it.
        /// </summary>
        constexpr int kSentRootLookPages = 2;

        /// <summary>The computer's DNS host name: half of an install's identity in the channel (TEAMS_CHANNEL.md §15.3).</summary>
        /// <returns>The name; "" when Windows cannot say (the install's label then says "this PC").</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
        std::wstring ComputerNameOrEmpty()
        {
            wchar_t name[256] = {};
            DWORD length = 256; // in: the buffer's size in characters; out: the name's length without its terminator
            if (!::GetComputerNameExW(ComputerNameDnsHostname, name, &length))
            {
                return {};
            }
            return std::wstring{ name, length };
        }

        /// <summary>
        /// A window action's ONE answer (Telegram's SessionActionAnswer): every window that hosts nothing drops its copy of the
        /// reply without a call, so when the last copy goes unclaimed, `onUnanswered` tells the owner that no window answered.
        /// </summary>
        class AnswerOnce
        {
        public:
            /// <summary>Arms the guard.</summary>
            /// <param name="onUnanswered">The "no window answered" report (a throw is logged and dropped).</param>
            explicit AnswerOnce(std::function<void()> onUnanswered) noexcept :
                _onUnanswered{ std::move(onUnanswered) }
            {
            }

            /// <summary>Runs the report when no window claimed the answer; contains anything it throws (a destructor never throws).</summary>
            ~AnswerOnce()
            {
                if (_claimed.exchange(true))
                {
                    return;
                }
                try
                {
                    if (_onUnanswered)
                    {
                        _onUnanswered();
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the "no window answered" line is lost; the owner sees no answer for this command.
                    LogSwallowedException(L"TeamsService AnswerOnce (no window answered)");
                }
            }

            AnswerOnce(const AnswerOnce&) = delete;
            AnswerOnce& operator=(const AnswerOnce&) = delete;

            /// <summary>Claims the one answer for the calling reply.</summary>
            /// <returns>True for the first caller only.</returns>
            bool Claim() noexcept
            {
                return !_claimed.exchange(true);
            }

        private:
            /// <summary>A window answered (or the destructor ran).</summary>
            std::atomic<bool> _claimed{ false };
            /// <summary>The "no window answered" report.</summary>
            std::function<void()> _onUnanswered;
        };

        /// <summary>A file's size, without opening it (the transcript claude appends to).</summary>
        /// <param name="path">The file.</param>
        /// <returns>The size in bytes; -1 when the file is gone or cannot be read.</returns>
        int64_t FileSizeOf(const std::wstring& path) noexcept
        {
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attributes))
            {
                return -1;
            }
            return static_cast<int64_t>((static_cast<uint64_t>(attributes.nFileSizeHigh) << 32) | attributes.nFileSizeLow);
        }

        /// <summary>
        /// Reads [from, to) of a file, or less when the file is shorter now. Shared read, write and delete: claude appends to
        /// the transcript while this reads, and must never be blocked by it.
        /// </summary>
        /// <param name="path">The file.</param>
        /// <param name="from">The first byte.</param>
        /// <param name="to">The byte after the last.</param>
        /// <returns>The bytes read (fewer when the file is shorter or cannot be read).</returns>
        /// <exception cref="std::bad_alloc">If the buffer cannot be allocated.</exception>
        std::string ReadFileRange(const std::wstring& path, int64_t from, int64_t to)
        {
            std::string out;
            if (to <= from)
            {
                return out;
            }
            // Closes the handle on every path, an allocation failure's too (it goes to the caller, whose pass is lost and logged).
            struct HandleCloser
            {
                HANDLE h;
                ~HandleCloser()
                {
                    if (h != INVALID_HANDLE_VALUE)
                    {
                        ::CloseHandle(h);
                    }
                }
            };
            const HandleCloser file{ ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                                   FILE_ATTRIBUTE_NORMAL, nullptr) };
            if (file.h == INVALID_HANDLE_VALUE)
            {
                return out;
            }
            LARGE_INTEGER pos{};
            pos.QuadPart = from;
            if (::SetFilePointerEx(file.h, pos, nullptr, FILE_BEGIN))
            {
                out.resize(static_cast<size_t>(to - from));
                size_t got = 0;
                while (got < out.size())
                {
                    DWORD read = 0;
                    const DWORD want = static_cast<DWORD>((std::min)(out.size() - got, size_t{ 16u * 1024u * 1024u }));
                    if (!::ReadFile(file.h, out.data() + got, want, &read, nullptr) || read == 0)
                    {
                        break;
                    }
                    got += read;
                }
                out.resize(got);
            }
            return out;
        }

        /// <summary>
        /// Reads the COMPLETE lines of [from, size) — at most `firstWindow` bytes, more when not one line ends in it (growing ×4
        /// up to kWindowMaxBytes): the bytes up to and including the last newline read. A torn last line (still being written)
        /// is never part of it.
        /// </summary>
        /// <param name="path">The transcript.</param>
        /// <param name="from">A line start.</param>
        /// <param name="size">The file's size.</param>
        /// <param name="firstWindow">The first window's size.</param>
        /// <param name="skipTo">Receives where to go on when one line is longer than the largest window (-1 = no skip).</param>
        /// <param name="reachedEnd">Receives whether the read reached the file's end: every complete line of the file is in the
        /// result (a torn last line aside).</param>
        /// <returns>The complete lines' bytes ("" = none yet, or the file shrank).</returns>
        /// <exception cref="std::bad_alloc">If the buffer cannot be allocated.</exception>
        std::string ReadCompleteLines(const std::wstring& path, int64_t from, int64_t size, int64_t firstWindow, int64_t& skipTo, bool& reachedEnd)
        {
            skipTo = -1;
            reachedEnd = false;
            for (int64_t want = firstWindow;; want *= 4)
            {
                const int64_t to = (std::min)(size, from + want);
                std::string bytes = ReadFileRange(path, from, to);
                if (bytes.size() < static_cast<size_t>(to - from))
                {
                    return {}; // shrunk or gone: the next pass looks again
                }
                reachedEnd = to >= size;
                const size_t lastNl = bytes.rfind('\n');
                if (lastNl != std::string::npos)
                {
                    bytes.resize(lastNl + 1);
                    return bytes;
                }
                if (reachedEnd)
                {
                    return {}; // the only line left is still being written
                }
                if (want >= kWindowMaxBytes)
                {
                    skipTo = to; // one line longer than the largest window: skipped (its torn rest reads as unparsable)
                    return {};
                }
            }
        }

        /// <summary>
        /// The state document's round trip: what this build makes of a stored document, so what it does not understand (a
        /// newer build's members) is kept by the save (PERSISTENCE.md §17).
        /// </summary>
        /// <param name="disk">The stored document.</param>
        /// <returns>This build's document for it (an empty object for a document it cannot read).</returns>
        /// <exception cref="std::bad_alloc">If the document cannot be allocated.</exception>
        json::Value TeamsStateRoundTrip(const json::Value& disk)
        {
            if (auto s = ChannelStateFromJson(disk))
            {
                return ChannelStateToJson(*s);
            }
            return json::Value::MkObj();
        }

        /// <summary>
        /// The residue of a stored state document (PERSISTENCE.md §17): what it holds that this build's loader does not read
        /// — found by running the round trip over THIS document with its lookups observed, as the Telegram bot's store does
        /// (Messaging.cpp StateDocumentResidue). Every save puts it back into the document it writes, so a newer build's
        /// members outlive an older build's saves.
        /// </summary>
        /// <param name="stored">The document as the store holds it.</param>
        /// <returns>The residue; null when this build represents the whole document.</returns>
        /// <exception cref="std::bad_alloc">If the residue cannot be allocated.</exception>
        std::shared_ptr<const StateCompat::ResidueNode> TeamsStateResidue(const json::Value& stored)
        {
            StateCompat::LookedKeys looked;
            json::Value roundTrip;
            {
                // Only the loader's run over `stored` is observed: a member it asked for is one this build understands.
                StateCompat::ObserveLookups observe{ looked };
                roundTrip = TeamsStateRoundTrip(stored);
            }
            // Evidence that is not complete (an allocation failed while it was recorded) keeps every unwritten member.
            StateCompat::ResidueNode residue = StateCompat::ExtractResidue(stored, roundTrip, true, looked.Complete() ? &looked : nullptr);
            if (residue.empty())
            {
                return nullptr;
            }
            return std::make_shared<const StateCompat::ResidueNode>(std::move(residue));
        }

        /// <summary>
        /// This build's writer stamp (StateCompat::WriterStamp): the first member of every state document it stores, as on
        /// every other state document of the profile. Built once per process.
        /// </summary>
        /// <returns>The stamp.</returns>
        /// <exception cref="std::bad_alloc">If the stamp cannot be allocated (at the first call).</exception>
        const json::Value& TeamsWriterStamp()
        {
            static const json::Value stamp = [] {
                const auto writer = StateBackups::CurrentWriter();
                return StateCompat::WriterStamp(writer.version.empty() ? std::wstring{ L"0.0.0.0" } : writer.version,
                                                writer.install.empty() ? std::wstring{ L"unknown" } : writer.install);
            }();
            return stamp;
        }

        /// <summary>
        /// Renames a state store that cannot be used aside, with its write-ahead log and shared-memory files:
        /// "&lt;store&gt;.could-not-read-&lt;yyyymmdd-hhmmss&gt;" (the state-file guard's naming, and the Telegram bot's for its
        /// store). Its bytes are kept for a look later and never written over (Rule #16).
        /// </summary>
        /// <param name="dbPath">The store's file.</param>
        /// <returns>The new name of the database file; "" when it could not be moved (the caller then leaves the store
        /// where it is and does not make one over it).</returns>
        std::wstring SetStoreAside(const std::wstring& dbPath) noexcept
        {
            try
            {
                SYSTEMTIME st{};
                ::GetLocalTime(&st);
                wchar_t stamp[32]{};
                ::swprintf_s(stamp, L"%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
                // A second set-aside within the same second (or a name left from an earlier one) takes the next free number.
                std::wstring aside = dbPath + L".could-not-read-" + stamp;
                bool moved = ::MoveFileExW(dbPath.c_str(), aside.c_str(), 0) != FALSE;
                for (int n = 2; !moved && n < 100 && ::GetLastError() == ERROR_ALREADY_EXISTS; ++n)
                {
                    aside = dbPath + L".could-not-read-" + stamp + L"-" + std::to_wstring(n);
                    moved = ::MoveFileExW(dbPath.c_str(), aside.c_str(), 0) != FALSE;
                }
                if (!moved)
                {
                    return {};
                }
                // The log holds commits the database file has not taken in: it goes with it (a look later opens the pair).
                for (const wchar_t* suffix : { L"-wal", L"-shm" })
                {
                    const std::wstring from = dbPath + suffix;
                    if (::GetFileAttributesW(from.c_str()) != INVALID_FILE_ATTRIBUTES)
                    {
                        ::MoveFileExW(from.c_str(), (aside + suffix).c_str(), 0);
                    }
                }
                return aside;
            }
            catch (...)
            {
                // Rule #18. Recovery: "" — the store stays where it is, untouched, and the connector waits for it.
                LogSwallowedException(L"TeamsService SetStoreAside");
                return {};
            }
        }

        /// <summary>
        /// Does a session's tab wait at the conversation hold's gate (OBSERVER.md §22)? The gate keeps a HELD file while it
        /// waits, and it READS KEYS: an Enter written into the tab then means "start a second claude on this conversation
        /// anyway". The card's raw Enter asks this before anything is written (§15.9). The test is the Telegram bot's own
        /// (MessagingService::_conversationHoldWaiting): the file parses, and its gate process lives — a gate that was killed
        /// with its tab leaves the file behind, and a file that is being written this instant reads as "not waiting".
        /// </summary>
        /// <param name="profileDir">The active profile (the HELD files are under it).</param>
        /// <param name="sessionId">The session (an id not in claude's own form names no HELD file, and is never put into a path).</param>
        /// <returns>True when a live gate waits for this conversation.</returns>
        /// <exception cref="std::bad_alloc">If the file's text cannot be allocated.</exception>
        bool ConversationHoldWaits(const std::wstring& profileDir, const std::wstring& sessionId)
        {
            if (!IsConversationHoldId(sessionId))
            {
                return false;
            }
            const std::wstring path = ConversationHoldHeldPathIn(profileDir, sessionId);
            const int64_t size = FileSizeOf(path);
            if (size <= 0 || size > 64 * 1024)
            {
                return false; // not there, empty, or far too large for a HELD file (a few hundred bytes)
            }
            const std::string bytes = ReadFileRange(path, 0, size);
            if (bytes.empty())
            {
                return false;
            }
            const auto file = ParseConversationHoldFile(Utf16FromUtf8(bytes));
            return file && ProcessAlive(file->gatePid);
        }

        /// <summary>The tick looks at the conversation hold's files at most this often (a folder listing; a file read per waiting gate).</summary>
        constexpr int64_t kConvHoldStepGapMs = 2000;

        /// <summary>
        /// Reads a gate's HELD file (ConversationHold.h): a few hundred bytes of UTF-8. The gate writes it in one call, which
        /// a reader may meet half-written for an instant: the parser then misses a field, and the caller reads again later.
        /// </summary>
        /// <param name="path">The file.</param>
        /// <returns>What it says; nothing when it is not there, is empty, is far too large for a HELD file, or names no gate or no holder.</returns>
        /// <exception cref="std::bad_alloc">If the file's text cannot be allocated.</exception>
        std::optional<ConversationHoldFile> ReadHeldFile(const std::wstring& path)
        {
            const int64_t size = FileSizeOf(path);
            if (size <= 0 || size > 64 * 1024)
            {
                return std::nullopt;
            }
            const std::string bytes = ReadFileRange(path, 0, size);
            if (bytes.empty())
            {
                return std::nullopt;
            }
            return ParseConversationHoldFile(Utf16FromUtf8(bytes));
        }

        /// <summary>One gate that waits now (ReadWaitingGates).</summary>
        struct WaitingGate
        {
            /// <summary>The conversation its tab would resume.</summary>
            std::wstring sessionId;
            /// <summary>What its HELD file says.</summary>
            ConversationHoldFile file;
        };

        /// <summary>
        /// The gates that wait now (OBSERVER.md §22): every HELD file under the profile whose name is a conversation id,
        /// that parses, and whose gate process lives. A HELD file whose gate process is GONE is removed here — its tab
        /// was closed while it waited, so its own clean-up never ran, and nothing waits (the Telegram bot's hold pass
        /// removes it the same way; whichever comes first does it, and a file that is gone already is no error).
        /// </summary>
        /// <param name="profileDir">The active profile.</param>
        /// <param name="stale">Receives each removed file's conversation and its dead gate's process, for the log.</param>
        /// <returns>The waiting gates, in the folder's order.</returns>
        /// <exception cref="std::bad_alloc">If a name or a file's text cannot be allocated.</exception>
        std::vector<WaitingGate> ReadWaitingGates(const std::wstring& profileDir, std::vector<std::pair<std::wstring, uint32_t>>& stale)
        {
            std::vector<WaitingGate> gates;
            std::wstring folder = profileDir;
            if (!folder.empty() && folder.back() != L'\\' && folder.back() != L'/')
            {
                folder += L'\\';
            }
            folder += kConversationHoldFolder;
            WIN32_FIND_DATAW fd{};
            const HANDLE find = ::FindFirstFileW((folder + L"\\*.held").c_str(), &fd);
            if (find == INVALID_HANDLE_VALUE)
            {
                return gates; // no folder, or no HELD file: the usual case
            }
            // The search handle goes back on every way out (a file's text that cannot be allocated throws).
            struct FindCloser
            {
                HANDLE handle;
                ~FindCloser()
                {
                    ::FindClose(handle);
                }
            } closer{ find };
            constexpr std::wstring_view kSuffix = L".held";
            do
            {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                {
                    continue;
                }
                const std::wstring name{ fd.cFileName };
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
                const std::optional<ConversationHoldFile> file = ReadHeldFile(path);
                if (!file)
                {
                    continue; // being written this instant, or torn: the next look reads it again
                }
                if (!ProcessAlive(file->gatePid))
                {
                    ::DeleteFileW(path.c_str());
                    stale.emplace_back(id, file->gatePid);
                    continue;
                }
                gates.push_back(WaitingGate{ id, *file });
            } while (::FindNextFileW(find, &fd));
            return gates;
        }

        /// <summary>
        /// Writes a gate's GO file atomically (a sibling under another name, then a move over the target), so the gate —
        /// which reads it every quarter second — never meets half a process id (the Telegram bot's own writer, in its
        /// Messaging.Hold.cpp, does the same; the file's text is ConversationHoldGoFileText's ASCII digits).
        /// </summary>
        /// <param name="path">The GO file (ConversationHoldGoPathIn).</param>
        /// <param name="text">Its text.</param>
        /// <returns>True when the file is in place; false otherwise (GetLastError says why for the last step that failed).</returns>
        bool WriteGoFile(const std::wstring& path, const std::wstring& text) noexcept
        {
            try
            {
                std::string bytes;
                bytes.reserve(text.size());
                for (const wchar_t c : text)
                {
                    bytes.push_back(static_cast<char>(c & 0x7F)); // ASCII digits only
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
            catch (...)
            {
                // Rule #18. Recovery: nothing was written (or only the sibling, which the next write replaces): "not started".
                LogSwallowedException(L"TeamsService WriteGoFile");
                return false;
            }
        }

        /// <summary>A clock word the owner reads ("14:09", local time).</summary>
        /// <param name="unixMs">The time (Unix ms).</param>
        /// <returns>The word ("" when the time cannot be converted).</returns>
        /// <exception cref="std::bad_alloc">If the word cannot be allocated.</exception>
        std::wstring ClockWord(int64_t unixMs)
        {
            const std::time_t t = static_cast<std::time_t>(unixMs / 1000);
            std::tm local{};
            if (localtime_s(&local, &t) != 0)
            {
                return {};
            }
            wchar_t buf[8] = {};
            swprintf_s(buf, L"%02d:%02d", local.tm_hour, local.tm_min);
            return buf;
        }

        /// <summary>A day and a clock word the owner reads ("2026-12-23 14:09", local time): since when a lease holds the channel.</summary>
        /// <param name="unixMs">The time (Unix ms).</param>
        /// <returns>The words ("" when the time cannot be converted).</returns>
        /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
        std::wstring DateClockWord(int64_t unixMs)
        {
            const std::time_t t = static_cast<std::time_t>(unixMs / 1000);
            std::tm local{};
            if (localtime_s(&local, &t) != 0)
            {
                return {};
            }
            wchar_t buf[24] = {};
            swprintf_s(buf, L"%04d-%02d-%02d %02d:%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
            return buf;
        }

        /// <summary>An answer in a few words for the status line and the log ("HTTP 403 Forbidden: …", "aborted").</summary>
        /// <param name="r">The answer.</param>
        /// <returns>The words.</returns>
        /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
        std::wstring Describe(const GraphResult& r)
        {
            if (r.httpStatus == 0)
            {
                return r.description.empty() ? std::wstring{ L"no answer" } : r.description;
            }
            std::wstring s = L"HTTP " + std::to_wstring(r.httpStatus);
            if (!r.errorCode.empty())
            {
                s += L" " + r.errorCode;
            }
            if (!r.description.empty() && r.description != r.errorCode)
            {
                s += L": " + r.description;
            }
            return s;
        }

        /// <summary>A source's name in the status line.</summary>
        /// <param name="source">The router's index.</param>
        /// <returns>"the app" or "the Azure CLI".</returns>
        const wchar_t* SourceWord(size_t source) noexcept
        {
            return source == 0 ? L"the app" : L"the Azure CLI";
        }

        /// <summary>A source's name in the log.</summary>
        /// <param name="source">The router's index.</param>
        /// <returns>"app" or "azure-cli".</returns>
        const wchar_t* SourceLogName(size_t source) noexcept
        {
            return source == 0 ? L"app" : L"azure-cli";
        }
    }

    TeamsService::TeamsService(std::shared_ptr<SessionRegistry> registry, std::shared_ptr<Scheduler> scheduler, std::wstring profileDir, Msg::ServiceHooks hooks) :
        _registry(std::move(registry)),
        _scheduler(std::move(scheduler)),
        _profileDir(std::move(profileDir)),
        _hooks(std::move(hooks)),
        _app(_profileDir),
        _cli(std::make_shared<AzureCliSource>())
    {
        // §15.3: who this install is in a channel — from the computer's name and the profile's folder, which a lost state
        // file does not change.
        _install = InstallIdentityOf(ComputerNameOrEmpty(), _profileDir);
        // §15.12 (M15): where a session's note lives — the session store of the profile this service was given.
        _sessionStoreDir = _profileDir + L"\\session-store";
        // §15.12 (M15): the engine's own entry points behind /retitle and /btw. The harness replaces them (its peer), so a
        // test never starts a claude and never writes a btw thread into a real profile.
        _retitleAsk = [](const std::wstring& sessionId, const std::wstring& wish, AiRetitleDone done) { return RequestAiRetitle(sessionId, wish, std::move(done)); };
        _btw.ask = [](const SideQuestionRequest& request) { return AskSideQuestion(request); };
        _btw.loadThread = [](const std::wstring& sessionId, bool& readable) { return LoadSideQuestionThread(sessionId, readable); };
        _btw.saveExchange = [](const std::wstring& sessionId, const SideQuestionExchange& exchange) { return SaveSideQuestionExchange(sessionId, exchange); };
        _btw.clearThread = [](const std::wstring& sessionId) { return ClearSideQuestionThread(sessionId); };
        _btw.conversationOf = [](const SessionInfo& s) -> std::wstring {
            // The session's own transcript, else — a fork with no message of its own yet — its source's (the conversation
            // is the same one: ResolveClaudeDisplayTranscript's rule, and the Telegram bot's for its /btw).
            if (!ResolveClaudeTranscriptPath(s.id).empty())
            {
                return s.id;
            }
            if (!s.forkParentId.empty() && !ResolveClaudeTranscriptPath(s.forkParentId).empty())
            {
                return s.forkParentId;
            }
            return {};
        };
    }

    TeamsService::~TeamsService()
    {
        Stop();
    }

    void TeamsService::_log(const std::wstring& line) const noexcept
    {
        try
        {
            AppendStateLog(L"hooks.log", line + L"\n");
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE: the logger itself failed; there is nothing left to report through (Rule #18's exemption).
        }
    }

    void TeamsService::_noteProblem(std::wstring problem) noexcept
    {
        try
        {
            bool changed = false;
            {
                std::lock_guard lk{ _mtx };
                changed = problem != _problem;
                _problem = problem;
            }
            if (changed && !problem.empty())
            {
                _log(L"[teams] " + problem);
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_noteProblem");
        }
    }

    void TeamsService::_wake() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                _tickWake = true;
            }
            _cv.notify_all();
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_wake");
        }
    }

    // ===== Apply, start, stop ================================================================================================

    void TeamsService::Apply(const AppSettings& settings) noexcept
    {
        try
        {
            std::lock_guard applyLk{ _applyMtx };
            const TeamsConfig next = TeamsConfigFrom(settings);
            TeamsConfig current;
            bool running = false;
            {
                std::lock_guard lk{ _mtx };
                current = _config;
                running = _running;
            }
            const bool wants = WantsToRun(next);
            // A restart stops BEFORE the new config is set: the old threads must never act on the new channel with the old
            // channel's state (a legend id of one channel edited in another).
            if (running && (!wants || RestartNeeded(current, next)))
            {
                _stop();
                running = false;
            }
            bool searchThinkingChanged = false;
            std::shared_ptr<Msg::SearchBridge> search;
            {
                std::lock_guard lk{ _mtx };
                _config = next;
                _colorMode = settings.tabColorMode;
                // §5: a session gets a thread by Telegram's rule, with Telegram's idle grace (one setting for both connectors).
                _idleGraceMs = static_cast<int64_t>(ClampMessagingIdleGraceMinutes(settings.messagingIdleGraceMinutes)) * 60'000;
                // §8 📜: the level a bare /allscreen draws is the cog's Messaging tab's (one setting for both connectors).
                _allScreenLevel = Msg::AllScreenLevelSetting(settings.messagingAllScreenLevel);
                // §9.3: the Search conversation's thinking level, the cog's Messaging tab's (one setting for both connectors);
                // a running bridge takes it below, outside the lock.
                searchThinkingChanged = _searchThinking != settings.messagingSearchThinking;
                _searchThinking = settings.messagingSearchThinking;
                // §15.12: what a new session's model step lists — the launch menu's spec and the model its "Default" names
                // (the settings every launch at the PC uses). Read by the next model step: no restart.
                _launchModelsSpec = settings.launchModels;
                _settingsModel = settings.model;
                // §15.10: the app's master switch for notifications decides whether a lost reader is told at the PC too.
                _pcNotifications = settings.notificationsEnabled;
                search = _search;
                _autoSignInTried = false; // each Apply may offer one new sign-in code (a cog Save is a way to ask for one)
            }
            if (search && searchThinkingChanged)
            {
                // The RUNNING conversation takes the new level from its next request (SetThinkingLevel never throws).
                search->SetThinkingLevel(settings.messagingSearchThinking);
            }
            _app.Configure(next.clientId, next.tenant);
            if (wants && !running)
            {
                _start();
            }
            else if (!wants && (current.enabled != next.enabled || current.channelId != next.channelId || current.soleMemberConfirmed != next.soleMemberConfirmed))
            {
                // Why it does not run, once per change: off; no channel; or no word from the owner that the channel is theirs
                // alone (§15.4: every post reads as the owner's own words).
                const bool channelSet = !next.teamId.empty() && !next.channelId.empty();
                _log(!next.enabled ? L"[teams] off" :
                     !channelSet   ? L"[teams] not started: set the team and the channel (teamsTeamId, teamsChannelId)" :
                                     L"[teams] not started: confirm that you are the channel's only member (teamsSoleMemberConfirmed)");
            }
            _wake();
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::Apply");
        }
    }

    void TeamsService::Stop() noexcept
    {
        try
        {
            std::lock_guard applyLk{ _applyMtx };
            _stop();
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::Stop");
        }
    }

    bool TeamsService::Running() const noexcept
    {
        try
        {
            std::lock_guard lk{ _mtx };
            return _running;
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::Running");
            return false;
        }
    }

    void TeamsService::_start() noexcept
    {
        try
        {
            const std::wstring dir = _profileDir + L"\\messaging\\teams";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            if (ec)
            {
                // The state store cannot be made without its folder: the tick's load says so in the status line and tries
                // again every minute (§15.11); nothing is posted meanwhile.
                _log(L"[teams] could not create " + dir + L" (error " + std::to_wstring(ec.value()) + L")");
            }
            TeamsConfig config;
            {
                std::lock_guard lk{ _mtx };
                config = _config;
                _stopping = false;
                _tickWake = false;
                _http = std::make_shared<GraphClient>();
                _stateFile = dir + L"\\" + ChannelStateDbLeaf(_config.teamId, _config.channelId);
                // An empty state for this channel until the tick loads its store: nothing of a channel this service ran on
                // before (its legend id, its threads) may be shown or acted on meanwhile.
                _state = ChannelState{};
                _state.teamId = _config.teamId;
                _state.channelId = _config.channelId;
                _stateDirty = false;
                _lastPruneMs = 0;
                // §15.11: what this run knows as its own posts outside the session threads, and the cards a read of the
                // channel found, are this run's (a new run reads the channel again when it must).
                _runOwnPosts.clear();
                _adoptCandidates.clear();
                _searchCandidateId.clear();
                _searchCandidateMs = 0;
                _adoptDue = false;
                _adoptSeenCount = 0;
                _owner = Owner{};
                // What a stopped run had in flight (a history window, a root post) is not waited for: its answers never came.
                _runtime.clear();
                _lastThreadsStepMs = 0;
                // §15.10: the drawing-only card edits count their gap from this run, and the posts whose answers came are
                // this run's (the outbox, whose retries ask about them, is this run's too).
                _lastSlowCardEditMs = 0;
                _answeredPostMs.clear();
                // M4: the poll's clocks. The run's start names the run (LaunchAsk::runMs) and bounds the Search thread's
                // requests; since M9 a reply's or a post's AGE by Graph's clock decides what it does (§15.9), not this.
                _startedMs = TeamsNowMs();
                _stateLoaded = false;
                // §15.7: the pace's triggers (the start itself is one: _pollLoop counts from _startedMs), and the poll's reads.
                _lastOwnerActionMs = 0;
                _lastAlertMs = 0;
                _pollSoon = false;
                _lastPollEndMs = 0;
                _pollStartMs = 0;
                _prevPollStartMs = 0;
                _pendingReads.clear();
                _readArrival = 0;
                _fullSync = false;
                _threadActiveMs.clear();
                _threadWriteEndedMs.clear();
                _lastReadMs = 0;
                _tracks.clear();
                _teamsPrompts.clear();
                _ownFingerprints.clear();
                _lastEscMs.clear();
                _lastEnterKeyMs.clear();
                // §15.12: a stopped run's question dialogs are gone with it (their requests were let go of at its stop), and
                // so are the approval notices that waited for a picture.
                _dialogs.clear();
                _asksSeen.clear();
                _approvalAlerts.clear();
                // §9.1: a new run's posts are new to it (a waiting step is known again by its watch); a launch a stopped run
                // asked binds nothing in this one (LaunchAsk::runMs), so its session may get a thread of its own.
                _wizardRoots.clear();
                _wizardRepliesMs.clear();
                _launching.clear();
                _wantThread.clear(); // a fork asked by a stopped run gets a thread by Telegram's rule only
                // §15.3 / §15.4: every run makes the start's checks again — the channel's kind, then who holds the channel.
                // Until they are done nothing is posted and nothing of the channel is acted on.
                _hold = Hold::Checking;
                _channelKind = ChannelKind::Unknown;
                _kindDecided = false;
                _kindRetryAtMs = 0;
                _kindAskedWith = 0;
                _silentCheckedMs = 0;
                _channelSearched = false;
                _legendCandidateId.clear();
                _legendCandidateMs = 0;
                _leaseDecided = false;
                _leasePosting = false;
                _holder = LeaseInfo{};
                _takeOverWanted = false;
                _heldRoots.clear();
                _checkingLink.clear();
                _pollNow = false;
                _readLostSinceMs = 0;
                _editLostSinceMs = 0;
                // §9.3: a request written in the Search thread before this run is not run (_searchStep bounds its reads by the
                // run's start in Graph's clock; this mark only moves past the replies this run read); the last answer's rows
                // are forgotten (a number after a restart asks to search again).
                _searchReadToMs = 0;
                _searchRows.clear();
                // §15.12: no answer of this run yet. A watch that an earlier run left on its answer names a key this run
                // never has, so an emoji on it is answered "not the newest answer" and its watch ends.
                _searchAnswerSerial = 0;
                _searchAnswerKey.clear();
                // §15.9: what this run told and checked of the waiting replies.
                _waitingRefusedMs.clear();
                _preSendAliveMs.clear();
                // §15.12: the hold notices this run queued (a stopped run's answers never came: a notice that was posted is
                // known by its watch), the notes its cards showed (read again at each card's first build), and the side
                // questions that waited. `_btwRunning` stays: a worker of the stopped run may still wait for its answer,
                // and takes its own entry out when it ends.
                _lastConvHoldStepMs = 0;
                _holdNoticed.clear();
                _notesShown.clear();
                _notesEpochSeen = 0;
                _notesEpochKnown = false;
                _btwQueue.clear();
                _searchPosting = false;
                _searchRetryAtMs = 0;
                _outbox.clear();
                _refused.clear();
                _nextSendMs = 0;
                _legendPosting = false;
                _legendEditQueued = false;
                _legendRetryAtMs = 0;
                _legendBoardHash = 0;
                _lastLegendEditMs = 0;
                _lastLegendBuildMs = 0;
                _postsBy.clear();
                _editsBy.clear();
                _readsBy.clear();
                _reactsBy.clear();
                _cliProblem.clear();
                _problem.clear();
                _running = true;
            }
            try
            {
                _tick = std::thread([this] { _tickLoop(); });
                _send = std::thread([this] { _sendLoop(); });
                _poll = std::thread([this] { _pollLoop(); });
            }
            catch (...)
            {
                // Rule #18; recovery: what started is stopped again, and the status line says the connector could not start.
                LogSwallowedException(L"TeamsService::_start (threads)");
                _stop();
                _noteProblem(L"could not start its threads");
                return;
            }
            try
            {
                // §15.12: this run takes Claude's questions at the registry's door from now on (the acceptor itself refuses
                // until the install works in its channel and something reads and posts).
                _questionsStart();
            }
            catch (...)
            {
                // Rule #18; recovery: no question is answered from Teams in this run — each stays with the PC (and with the
                // Telegram bot, when it runs), and the mirror shows it.
                LogSwallowedException(L"TeamsService::_start (questions)");
            }
            if (_scheduler)
            {
                try
                {
                    // §15.9: the scheduler asks this connector about ITS prompts right before it sends one (a reply that was
                    // deleted or edited meanwhile). The check holds the service weakly: a service that is gone answers "send".
                    const std::weak_ptr<TeamsService> weak = weak_from_this();
                    _scheduler->SetRemotePreSendCheck(std::wstring{ kTeamsSourcePrefix }, [weak](const std::wstring& sessionId, const QueuedPrompt& prompt) {
                        const auto self = weak.lock();
                        return self ? self->_preSendCheck(sessionId, prompt) : true;
                    });
                }
                catch (...)
                {
                    // Rule #18; recovery: no check before a send in this run — a reply deleted or edited after its last read
                    // is sent as it was queued.
                    LogSwallowedException(L"TeamsService::_start (the check before a send)");
                }
            }
            _log(L"[teams] started: team " + config.teamId + L", channel " + config.channelId + (config.clientId.empty() ? L", no app" : L", app " + config.clientId) +
                 (config.useAzureCli ? L", the Azure CLI on" : L", the Azure CLI off"));
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_start");
        }
    }

    void TeamsService::_stop() noexcept
    {
        try
        {
            std::shared_ptr<GraphClient> http;
            {
                std::lock_guard lk{ _mtx };
                if (!_running && !_tick.joinable() && !_send.joinable() && !_poll.joinable())
                {
                    return;
                }
                _stopping = true;
                http = _http;
            }
            _cv.notify_all();
            // §15.12: no question is taken at the door any more, and every request this run holds is let go of — before the
            // threads end, so a question hook never waits for a connector that is gone. Never throws.
            _questionsStop();
            if (_scheduler)
            {
                try
                {
                    // §15.9: the scheduler stops asking this connector before a send — its OWN prefix only (the Telegram
                    // bot's check stays). A check already running sees _stopping and answers "send".
                    _scheduler->SetRemotePreSendCheck(std::wstring{ kTeamsSourcePrefix }, nullptr);
                }
                catch (...)
                {
                    // Rule #18; recovery: the check stays installed; it holds the service weakly and answers "send".
                    LogSwallowedException(L"TeamsService::_stop (the check before a send)");
                }
            }
            // A call in flight returns at once ("aborted"), and no new one starts: the joins below never wait for the network.
            if (http)
            {
                http->Shutdown();
            }
            if (_tick.joinable())
            {
                _tick.join();
            }
            if (_send.joinable())
            {
                _send.join();
            }
            if (_poll.joinable())
            {
                _poll.join();
            }
            try
            {
                _saveState(true);
            }
            catch (...)
            {
                // Rule #18; recovery: the state keeps its last save (the next start mirrors from there).
                LogSwallowedException(L"TeamsService::_stop (save)");
            }
            try
            {
                // §15.11: the store is closed with the run — its log folded into the database file, its lock released. A
                // start in this process (another channel, a changed setting) opens its own; one left open here would keep
                // the lock, and the next start would find its store read-only.
                std::lock_guard saveLk{ _saveMtx };
                if (_stateDb)
                {
                    _stateDb->Checkpoint(true);
                    _stateDb.reset();
                }
                _stateDbResidue.reset();
                _stateWriteFailing = false;
            }
            catch (...)
            {
                // Rule #18; recovery: the store stays open until the service goes (its destructor closes it).
                LogSwallowedException(L"TeamsService::_stop (store)");
            }
            size_t dropped = 0;
            std::shared_ptr<Msg::SearchBridge> search;
            {
                std::lock_guard lk{ _mtx };
                dropped = _outbox.size();
                _outbox.clear();
                _running = false;
                _http.reset();
                // §9.3: the bridge detaches from the Search conversation (which is the process's and goes on); destroyed below,
                // outside the lock, so its detach never runs under _mtx.
                search = std::move(_search);
                _search.reset();
            }
            search.reset();
            _log(L"[teams] stopped" + (dropped ? L" (" + std::to_wstring(dropped) + L" queued calls dropped)" : std::wstring{}));
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_stop");
        }
    }

    // ===== the status line and the cog's buttons =============================================================================

    std::wstring TeamsService::StatusText() const
    {
        StatusFacts f;
        bool appConfigured = false;
        bool useCli = false;
        std::wstring cliProblem;
        {
            std::lock_guard lk{ _mtx };
            f.enabled = _config.enabled;
            f.channelSet = !_config.teamId.empty() && !_config.channelId.empty();
            f.running = _running;
            f.ownerName = _owner.name;
            f.postsBy = _postsBy;
            f.editsBy = _editsBy;
            f.readsBy = _readsBy;
            f.reactsBy = _reactsBy;
            f.threads = _state.threads.size();
            f.legendPosted = !_state.legendId.empty();
            f.problem = _problem;
            appConfigured = !_config.clientId.empty();
            useCli = _config.useAzureCli;
            cliProblem = _cliProblem;
            // §15.3 / §15.4 / §15.6: the owner's confirmation; why a running connector does no work; what is switched off.
            f.soleMemberConfirmed = _config.soleMemberConfirmed;
            if (_running)
            {
                // While the start's checks wait for a FIRST token there is nothing to check with: the line then says what
                // is missing (the sign-in), not that a check runs.
                if (_hold != Hold::Checking || !_postsBy.empty() || !_readsBy.empty())
                {
                    f.held = HeldLine(_hold, _channelKind, _holder);
                }
                if (_hold == Hold::Working && _kindDecided)
                {
                    f.notes = StatusNotes(_channelKind, _config.inbound);
                }
            }
        }
        if (const auto pending = _app.Pending())
        {
            f.signInUri = pending->verificationUri;
            f.signInCode = pending->userCode;
            f.signInUntil = ClockWord(pending->expiresMs);
        }
        // With no newer problem, the line names the first source that is not ready (the app's sign-in, then the CLI).
        if (f.problem.empty() && appConfigured && f.signInCode.empty())
        {
            const std::wstring app = _app.StateText();
            if (!app.empty() && app != L"ready")
            {
                f.problem = L"the app: " + app;
            }
        }
        if (f.problem.empty() && useCli)
        {
            if (!cliProblem.empty())
            {
                f.problem = cliProblem;
            }
            else
            {
                const std::wstring cli = _cli->StateText();
                if (!cli.empty() && cli != L"ready")
                {
                    f.problem = L"the Azure CLI: " + cli;
                }
            }
        }
        return BuildStatusLine(f);
    }

    void TeamsService::NoteAppClosing() noexcept
    {
        try
        {
            _saveState(true);
            // §15.11: the store's log is folded into the database file, so the file alone is the whole state (a copy of it
            // made after the app closed is complete). The store stays open: the process ends in a moment, and a save that
            // another thread makes until then still goes in.
            std::lock_guard saveLk{ _saveMtx };
            if (_stateDb)
            {
                _stateDb->Checkpoint(true);
            }
        }
        catch (...)
        {
            // Rule #18; recovery: the state keeps its last save.
            LogSwallowedException(L"TeamsService::NoteAppClosing");
        }
    }

    void TeamsService::SetSearchFactory(Msg::SearchBridgeFactory factory) noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                _searchFactory = std::move(factory);
            }
            _wake(); // a running connector posts the Search thread's root at its next tick
        }
        catch (...)
        {
            // Rule #18. Recovery: no search in this run (std::function's move does not throw; the lock might).
            LogSwallowedException(L"TeamsService::SetSearchFactory");
        }
    }

    void TeamsService::SetLaunchMenuSource(Msg::LaunchMenuSource source) noexcept
    {
        try
        {
            std::lock_guard lk{ _mtx };
            _launchMenuSource = std::move(source); // read by the next model step (a step already posted keeps its list)
        }
        catch (...)
        {
            // Rule #18. Recovery: the model step offers the settings' model and a typed id only.
            LogSwallowedException(L"TeamsService::SetLaunchMenuSource");
        }
    }

    void TeamsService::RequestSignIn() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                _signInWanted = true;
            }
            _wake();
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::RequestSignIn");
        }
    }

    void TeamsService::SignOut() noexcept
    {
        _app.SignOut();
        _wake();
    }

    void TeamsService::RequestTakeOver() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                _takeOverWanted = true;
            }
            LogNav(L"remote teams take over -> asked at the PC");
            _wake(); // the tick posts the lease (_holdStep)
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing was asked; the owner presses the button again.
            LogSwallowedException(L"TeamsService::RequestTakeOver");
        }
    }

    bool TeamsService::TakeOverOffered() const noexcept
    {
        try
        {
            std::lock_guard lk{ _mtx };
            return TakeOverIsOffered(_running, _hold);
        }
        catch (...)
        {
            // Rule #18. Recovery: the button stays greyed for this look; the cog's next refresh asks again.
            LogSwallowedException(L"TeamsService::TakeOverOffered");
            return false;
        }
    }

    void TeamsService::SetPcNotifier(std::function<void(const std::wstring&, const std::wstring&)> notifier) noexcept
    {
        try
        {
            std::lock_guard lk{ _mtx };
            _pcNotifier = std::move(notifier); // read by the tick's next capability step
        }
        catch (...)
        {
            // Rule #18. Recovery: no notification at the PC in this run (the channel's notice and the status line still say it).
            LogSwallowedException(L"TeamsService::SetPcNotifier");
        }
    }

    ChannelListResult TeamsService::ListChannels() noexcept
    {
        ChannelListResult out;
        try
        {
            std::shared_ptr<GraphClient> http;
            bool useCli = false;
            {
                std::lock_guard lk{ _mtx };
                http = _http;
                useCli = _config.useAzureCli;
            }
            if (!http)
            {
                // The connector does not run — no channel is set yet, which is the very case this list is for. A client of
                // this call's own; it ends with the call.
                http = std::make_shared<GraphClient>();
            }
            // The tokens. The Azure CLI's comes from a background run of `az` that the first question starts, so the list
            // waits for it a short time: a list that answered "no sign-in" two seconds before the token arrived would send
            // the owner away with nothing. A state that names a failure is the LAST run's, so even then it waits a moment.
            SourceTokens tokens = _sourceTokens(*http, useCli);
            for (int64_t waitedMs = 0; useCli && !tokens.cli && tokens.cliProblem.empty();)
            {
                const std::wstring state = _cli->StateText();
                const bool saysFailure = !state.empty() && state != L"ready";
                if (waitedMs >= (saysFailure ? kChannelListCliFailWaitMs : kChannelListCliWaitMs))
                {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(kChannelListCliPollMs));
                waitedMs += kChannelListCliPollMs;
                tokens = _sourceTokens(*http, useCli);
            }
            if (!tokens.app && !tokens.cli)
            {
                // Why nothing can list: the Azure CLI's own words when it is switched on (not found, run az login), else
                // what to switch on.
                if (!tokens.cliProblem.empty())
                {
                    out.problem = tokens.cliProblem;
                }
                else if (useCli)
                {
                    const std::wstring state = _cli->StateText();
                    out.problem = L"the Azure CLI: " + (state.empty() || state == L"ready" ? std::wstring{ L"its token did not come yet (press the button again)" } : state);
                }
                else
                {
                    out.problem = L"no sign-in can list your teams: switch on the Azure CLI's sign-in (and Save), or sign in to the app";
                }
                _log(L"[teams] channel list: " + out.problem);
                return out;
            }
            // One list, page by page. `take` gets each page's body; the answer that comes back is the first one that was
            // no success (the list stops there), else the last page's.
            const auto readPages = [&http](const std::wstring& firstPath, const std::wstring& bearer, std::wstring_view what, const std::function<void(const json::Value&)>& take) {
                GraphResult r;
                std::wstring next = firstPath;
                for (size_t page = 0; page < kChannelListMaxPages && !next.empty(); ++page)
                {
                    r = http->Call(L"GET", next, bearer, nullptr, what);
                    if (!r.Ok())
                    {
                        return r;
                    }
                    take(r.body);
                    next = r.body.StrAt(L"@odata.nextLink");
                }
                return r;
            };
            // The teams: each source that holds a scope for such a read is asked, the router's first choice first; one that
            // is refused is left out and the next one is asked (as the channel's kind is read, §15.4).
            std::vector<JoinedTeam> teams;
            std::optional<size_t> used;
            std::wstring refusal;
            std::vector<RefusedPair> asked;
            for (;;)
            {
                const std::optional<size_t> source = PickTokenFor(GraphOp::ReadMeta, tokens.views, asked);
                if (!source)
                {
                    break;
                }
                const AccessToken& token = *source == kAppSource ? *tokens.app : *tokens.cli;
                std::vector<JoinedTeam> got;
                const GraphResult r = readPages(JoinedTeamsPath(), token.token, L"joined teams", [&got](const json::Value& body) {
                    std::vector<JoinedTeam> page = ParseJoinedTeams(body);
                    got.insert(got.end(), std::make_move_iterator(page.begin()), std::make_move_iterator(page.end()));
                });
                if (r.Ok())
                {
                    teams = std::move(got);
                    used = source;
                    break;
                }
                refusal = std::wstring{ SourceWord(*source) } + L": " + Describe(r);
                if (r.aborted)
                {
                    break; // the connector stops: nobody else is asked
                }
                asked.emplace_back(*source, GraphOp::ReadMeta);
            }
            if (!used)
            {
                out.problem = refusal.empty() ? std::wstring{ L"no sign-in here holds a permission that lists your teams (the Azure CLI's does: az login)" } :
                                                L"your teams could not be listed (" + refusal + L")";
                _log(L"[teams] channel list: " + out.problem);
                return out;
            }
            // The channels, team by team, with the source that listed the teams. A team that cannot be read is counted and
            // left out: one refused team must not cost the owner the whole list.
            const AccessToken& token = *used == kAppSource ? *tokens.app : *tokens.cli;
            if (teams.size() > kChannelListMaxTeams)
            {
                out.teamsLeftOut += teams.size() - kChannelListMaxTeams;
                teams.resize(kChannelListMaxTeams);
            }
            for (const JoinedTeam& team : teams)
            {
                std::vector<ChannelChoice> got;
                const GraphResult r = readPages(TeamChannelsPath(team.id), token.token, L"team channels", [&got, &team](const json::Value& body) {
                    std::vector<ChannelChoice> page = ParseTeamChannels(body, team);
                    got.insert(got.end(), std::make_move_iterator(page.begin()), std::make_move_iterator(page.end()));
                });
                if (r.aborted)
                {
                    out.problem = L"the connector stopped while the list was read";
                    out.choices.clear();
                    return out;
                }
                if (!r.Ok())
                {
                    ++out.teamsLeftOut;
                    continue;
                }
                ++out.teamsRead;
                out.choices.insert(out.choices.end(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
            }
            SortChannelChoices(out.choices);
            // Counts only: a team's or a channel's name is the owner's own data, and hooks.log is a diagnostic log.
            _log(L"[teams] channel list: " + std::to_wstring(out.choices.size()) + L" channel(s) in " + std::to_wstring(out.teamsRead) + L" team(s) by " + SourceLogName(*used) +
                 (out.teamsLeftOut > 0 ? L", " + std::to_wstring(out.teamsLeftOut) + L" team(s) left out" : std::wstring{}));
            return out;
        }
        catch (...)
        {
            // Rule #18. Recovery: no list; the two ids can still be typed.
            LogSwallowedException(L"TeamsService::ListChannels");
            out.choices.clear();
            try
            {
                out.problem = L"the list failed (hooks.log says why)";
            }
            catch (...)
            {
                // std::bad_alloc for the words themselves: the result names no problem, and the cog shows an empty list.
                LogSwallowedException(L"TeamsService::ListChannels (the failure's words)");
            }
            return out;
        }
    }

    // ===== the tick ==========================================================================================================

    void TeamsService::_tickLoop() noexcept
    {
        // §15.11: the state is loaded from its store before anything of the channel is done — and when the store cannot be
        // used now, nothing IS done until a later try opens it. A connector that works with no memory of what it posted
        // makes every thread a second time; one that waits costs the owner a minute and a line in the status.
        bool loaded = false;
        int64_t loadRetryAtMs = 0;
        for (;;)
        {
            try
            {
                {
                    std::lock_guard lk{ _mtx };
                    if (_stopping)
                    {
                        break;
                    }
                }
                if (!loaded && TeamsNowMs() >= loadRetryAtMs)
                {
                    try
                    {
                        loaded = _loadState();
                    }
                    catch (...)
                    {
                        // Rule #18; recovery: the store counts as not usable now, and is tried again in a minute. Nothing
                        // of it was replaced: a store is only ever written through its own connection.
                        LogSwallowedException(L"TeamsService::_loadState");
                        loaded = false;
                    }
                    if (loaded)
                    {
                        // The poll waits for this: it reads the delta link and the threads of the state just loaded.
                        {
                            std::lock_guard lk{ _mtx };
                            _stateLoaded = true;
                            if (_problem.rfind(L"the state store", 0) == 0)
                            {
                                _problem.clear(); // an earlier try's problem: the store opened
                            }
                        }
                        _cv.notify_all();
                    }
                    else
                    {
                        loadRetryAtMs = TeamsNowMs() + kStoreRetryMs;
                    }
                }
                if (loaded)
                {
                    _tickOnce(TeamsNowMs());
                }
            }
            catch (...)
            {
                // Rule #18; recovery: this pass is lost, the next one runs in a second.
                LogSwallowedException(L"TeamsService::_tickOnce");
            }
            try
            {
                std::unique_lock lk{ _mtx };
                // §9.1: a window's launch answer ends the wait too (its flag is set without _mtx: a wake-up lost to the race
                // between this check and the store costs one tick).
                _cv.wait_for(lk, std::chrono::milliseconds(1000), [this] { return _stopping || _tickWake || _launchAnswersPending.load(); });
                _tickWake = false;
            }
            catch (...)
            {
                LogSwallowedException(L"TeamsService::_tickLoop (wait)");
            }
        }
    }

    void TeamsService::_tickOnce(int64_t nowMs)
    {
        // First, and never throwing: it clears the flag that ends the tick's wait, so a step that throws below cannot keep the
        // wait from waiting (a busy loop); and before the threads, so a post bound to its new session is its thread in this pass.
        _settleLaunchAnswers(nowMs);
        _routeStep(nowMs);
        _signInStep(nowMs);
        // §15.4, §15.3: only an install that WORKS does the channel's work. A silent one, one the channel's kind refused and
        // one whose start checks still run post nothing and follow no session.
        const bool works = _startChecksStep(nowMs);
        if (works)
        {
            _capabilityStep(nowMs);
            // §15.10: after it (it keeps the loss's clock) — the PC's own notification of a lost reader. Never throws.
            _pcNoticeStep(nowMs);
            // §15.12: before the threads' pass — a note that was written since the last look is on its card in this pass.
            _notesStep();
            _threadsStep(nowMs);
            // §15.12: the conversation hold's notices, after the threads' pass (a session that just got its thread can be
            // told in this tick). Never throws.
            _convHoldStep(nowMs);
            // §15.12: after the threads' pass (a session that just became busy has its thread by now). It runs at every
            // tick, not at the threads' pace: a picture that was drawn wakes the tick, so the notice does not wait for
            // the next pass.
            _approvalAlertsStep(nowMs);
            _legendStep(nowMs);
            _searchRootStep(nowMs);
        }
        // §15.12: Claude's questions, at every tick (the registry's listener wakes it when one comes). An install that
        // does not work in its channel now — it went silent, or its channel's kind refused it — lets go of every question
        // it took while it worked: a question hook must never wait for a connector that cannot show its question.
        _questionsStep(nowMs, works);
        _housekeeping(nowMs);
    }

    bool TeamsService::_startChecksStep(int64_t nowMs)
    {
        // The channel's kind first, then (on the poll thread) who holds the channel.
        _kindStep(nowMs);
        _holdStep();
        Hold hold = Hold::Checking;
        bool mayPostLegend = false;
        {
            std::lock_guard lk{ _mtx };
            hold = _hold;
            // A legend is posted while the checks run only when no legend can be found: the channel was read whole and
            // holds none (nothing here can read it at all = a mirror, which _holdStep set to work already).
            mayPostLegend = _kindDecided && _state.legendId.empty() && _channelSearched;
        }
        if (hold == Hold::Checking && mayPostLegend)
        {
            // What the checks themselves need: a legend in a channel that has none (the lease hangs under it). Its answer
            // makes this install the channel's holder (_onLegendPosted).
            _legendStep(nowMs, true);
        }
        return hold == Hold::Working;
    }

    void TeamsService::_kindStep(int64_t nowMs)
    {
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        bool decided = false;
        ChannelKind known = ChannelKind::Unknown;
        unsigned askedWith = 0;
        int64_t startedMs = 0;
        {
            std::lock_guard lk{ _mtx };
            if (nowMs < _kindRetryAtMs)
            {
                return;
            }
            decided = _kindDecided;
            known = _channelKind;
            askedWith = _kindAskedWith;
            startedMs = _startedMs;
            http = _http;
            config = _config;
        }
        if (!http || (decided && known != ChannelKind::Unknown))
        {
            return; // a kind that Graph named stands for the whole run
        }
        const SourceTokens tokens = _sourceTokens(*http, config.useAzureCli);
        // Which sources are here now. A kind that nobody could read is asked again only when a source came that was not
        // asked: the owner signed in, or the Azure CLI's token arrived.
        const unsigned have = (tokens.app ? kSourceBitApp : 0u) | (tokens.cli ? kSourceBitCli : 0u);
        if (!ShouldAskChannelKind(decided, known, have, askedWith))
        {
            return; // nothing is signed in yet (nothing works anyway), or nobody new to ask
        }
        // Each source that holds a scope for it is asked, the router's first choice first. A source that is refused (a 403:
        // its scope did not do, a 404: it does not see the channel) is left out and the next one is asked.
        ChannelKind kind = ChannelKind::Unknown;
        std::vector<RefusedPair> asked;
        for (;;)
        {
            const std::optional<size_t> source = PickTokenFor(GraphOp::ReadMeta, tokens.views, asked);
            if (!source)
            {
                break; // no source is left: the kind stays unknown
            }
            const AccessToken& token = *source == kAppSource ? *tokens.app : *tokens.cli;
            const GraphResult r = http->Call(L"GET", ChannelFactsPath(config.teamId, config.channelId), token.token, nullptr, L"channel kind");
            _noteServerClock(r);
            if (r.aborted)
            {
                return; // the stop
            }
            if (r.Ok())
            {
                kind = ChannelKindFromWord(r.body.StrAt(L"membershipType"));
                break;
            }
            if (r.httpStatus == 401 || r.Retryable())
            {
                // No answer, a throttle, a server error, or a token that must be renewed: this says nothing about the channel.
                // Asked again later; until then the checks stay open and nothing is posted.
                if (r.httpStatus == 401)
                {
                    if (*source == kAppSource)
                    {
                        _app.Forget();
                    }
                    else
                    {
                        _cli->Forget();
                    }
                }
                std::lock_guard lk{ _mtx };
                _kindRetryAtMs = nowMs + kKindRetryMs;
                return;
            }
            asked.emplace_back(*source, GraphOp::ReadMeta);
        }
        if (kind == ChannelKind::Unknown && !decided)
        {
            // Nobody here could read the kind. A source that the settings name and that is not here yet may be the one that
            // can (the Azure CLI's token is the one that was measured to): the start waits for it a short time before it
            // runs with a kind that is not known. Without the wait, whichever token came first would decide, and a channel
            // that is not private would pass unchecked.
            if (ShouldWaitForKindSource(config.useAzureCli, !config.clientId.empty(), have, nowMs - startedMs))
            {
                std::lock_guard lk{ _mtx };
                _kindRetryAtMs = nowMs + kKindSourceRecheckMs;
                return;
            }
        }
        const bool allowed = ChannelKindAllowed(kind, config.allowSharedChannel);
        size_t dropped = 0;
        {
            std::lock_guard lk{ _mtx };
            _channelKind = kind;
            _kindDecided = true;
            _kindAskedWith = have;
            if (!allowed)
            {
                // Refused. At a start nothing was posted yet. When the kind was not known at the start and a later source
                // read it (this run worked meanwhile), the work stops here: the queued writes are dropped, and what the run
                // had in flight is forgotten, as a start forgets it.
                _hold = Hold::NotPrivate;
                dropped = _outbox.size();
                _outbox.clear();
                _heldRoots.clear();
                _checkingLink.clear();
                _pendingReads.clear();
                _runtime.clear();
                _tracks.clear();
                _legendPosting = false;
                _legendEditQueued = false;
                _searchPosting = false;
                _leasePosting = false;
            }
            _pollNow = true; // the poll waited for this answer
        }
        _cv.notify_all();
        if (decided && kind == ChannelKind::Unknown)
        {
            return; // asked again with the source that came, and still nobody could read it: it was said at the start
        }
        _log(std::wstring{ L"[teams] the channel is " } + ChannelKindWord(kind) +
             (allowed ? (kind == ChannelKind::Private ? L"" : (kind == ChannelKind::Unknown ? L" (no token could read its kind): it runs" : L": allowed by teamsAllowSharedChannel")) :
                        L": NOT started (use a private channel, or set teamsAllowSharedChannel)") +
             (dropped > 0 ? L"; " + std::to_wstring(dropped) + L" queued calls dropped" : std::wstring{}));
    }

    void TeamsService::_holdStep()
    {
        bool takeOver = false;
        bool nothingToTake = false;
        bool opened = false;
        {
            std::lock_guard lk{ _mtx };
            const bool canRead = !_readsBy.empty() && _config.inbound != InboundMode::None;
            if (_hold == Hold::Checking && _kindDecided && !canRead && !_postsBy.empty())
            {
                // §15.3: an install that cannot read cannot see a lease. It mirrors and takes nothing of the owner's as input,
                // so it cannot act on another install's posts. When a reader comes later, the poll asks for the lease then.
                _hold = Hold::Working;
                opened = true;
                if (_state.adopting)
                {
                    // §15.11: an install that cannot read cannot look through the channel for its cards either. A read
                    // that an earlier run began (it had a reader) is given up, so this run's new threads do not wait for it.
                    _state.adopting = false;
                    _stateDirty = true;
                }
            }
            if (_takeOverWanted && _kindDecided)
            {
                if (_hold == Hold::NotPrivate || _state.legendId.empty())
                {
                    // Nothing to take: the channel's kind refused the connector, or no legend is known (a lease hangs under
                    // a legend, and the install that makes the legend takes the channel by that).
                    _takeOverWanted = false;
                    nothingToTake = true;
                }
                else if (!_leasePosting && !_postsBy.empty())
                {
                    // Also for an install that holds the channel already: its lease is posted once more (that changes
                    // nothing in who holds it, and it puts a lease back whose first post failed).
                    _takeOverWanted = false;
                    takeOver = true;
                }
                // Else it waits: a lease is on its way, or nothing can post yet. The next tick looks again.
            }
        }
        if (opened)
        {
            _log(L"[teams] nothing here can read the channel: it works as a mirror (no lease is asked for)");
        }
        if (nothingToTake)
        {
            _log(L"[teams] take over: nothing to take (no legend is known, or the channel's kind refused the connector)");
        }
        if (takeOver)
        {
            _log(L"[teams] take over: this install posts its lease");
            _postLease(true);
        }
    }

    TeamsService::SourceTokens TeamsService::_sourceTokens(GraphClient& http, bool useCli)
    {
        SourceTokens t;
        if (_testAppToken)
        {
            // The harness (TeamsService.h _testAppToken): its token stands for the app's, and no sign-in or CLI is asked.
            t.app = _testAppToken;
        }
        else
        {
            t.app = _app.Token(http, false); // a refresh when its token is due; a fresh one costs a lock
        }
        if (useCli)
        {
            // The app's tenant, when known, so both tokens speak for the same tenant.
            t.cli = _cli->Token(t.app ? std::wstring_view{ t.app->claims.tenantId } : std::wstring_view{});
        }
        // Never post as someone else: an Azure CLI signed in to another account than the app's is left out.
        if (t.app && t.cli && !t.app->claims.oid.empty() && !detail::EqualsAsciiNoCase(t.app->claims.oid, t.cli->claims.oid))
        {
            t.cliProblem = L"the Azure CLI is signed in as " + (t.cli->claims.name.empty() ? std::wstring{ L"another account" } : t.cli->claims.name) +
                           L", not as the app's " + (t.app->claims.name.empty() ? std::wstring{ L"account" } : t.app->claims.name) + L": it is not used";
            t.cli.reset();
        }
        t.views.resize(2);
        t.views[kAppSource].name = L"app";
        t.views[kAppSource].available = t.app.has_value();
        if (t.app)
        {
            t.views[kAppSource].scopes = t.app->claims.scopes;
        }
        t.views[kCliSource].name = L"azure-cli";
        t.views[kCliSource].available = t.cli.has_value();
        if (t.cli)
        {
            t.views[kCliSource].scopes = t.cli->claims.scopes;
        }
        return t;
    }

    void TeamsService::_routeStep(int64_t nowMs)
    {
        std::shared_ptr<GraphClient> http;
        bool useCli = false;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            useCli = _config.useAzureCli;
        }
        if (!http)
        {
            return;
        }
        const SourceTokens t = _sourceTokens(*http, useCli);
        const std::vector<RefusedPair> refused = _refusedNow(nowMs);
        const auto word = [&](GraphOp op) {
            const auto k = PickTokenFor(op, t.views, refused);
            return k ? std::wstring{ SourceWord(*k) } : std::wstring{};
        };
        Owner owner;
        if (t.app)
        {
            owner = Owner{ t.app->claims.oid, t.app->claims.name };
        }
        else if (t.cli)
        {
            owner = Owner{ t.cli->claims.oid, t.cli->claims.name };
        }
        const std::wstring posts = word(GraphOp::Post);
        const std::wstring edits = word(GraphOp::Edit);
        const std::wstring reads = word(GraphOp::Read);
        const std::wstring reacts = word(GraphOp::React);
        std::wstring line;
        {
            std::lock_guard lk{ _mtx };
            // One log line whenever the routing changes (a sign-in finished, a token was refused, the CLI came or went).
            if (posts != _postsBy || edits != _editsBy || reads != _readsBy || reacts != _reactsBy)
            {
                line = L"[teams] routing: posts " + (posts.empty() ? std::wstring{ L"none" } : posts) + L", edits " + (edits.empty() ? std::wstring{ L"none" } : edits) +
                       L", reads " + (reads.empty() ? std::wstring{ L"none" } : reads) + L", reactions " + (reacts.empty() ? std::wstring{ L"none" } : reacts);
            }
            _postsBy = posts;
            _editsBy = edits;
            _readsBy = reads;
            _reactsBy = reacts;
            _cliProblem = t.cliProblem;
            if (!owner.id.empty())
            {
                _owner = owner;
            }
        }
        if (!line.empty())
        {
            _log(line);
        }
    }

    void TeamsService::_signInStep(int64_t nowMs)
    {
        std::shared_ptr<GraphClient> http;
        bool wanted = false;
        bool autoTried = false;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            wanted = _signInWanted;
            _signInWanted = false;
            autoTried = _autoSignInTried;
        }
        if (!http)
        {
            return;
        }
        if (!_app.Configured())
        {
            if (wanted)
            {
                _noteProblem(L"the sign-in needs an app (teamsClientId) and a tenant (teamsTenantId)");
            }
            return;
        }
        if (_app.Pending())
        {
            std::wstring error;
            const SignInPoll poll = _app.PollSignIn(*http, nowMs, error);
            if (poll == SignInPoll::Done)
            {
                _noteProblem(L"");
                _cv.notify_all(); // a write waiting for a token can go now
            }
            else if (poll == SignInPoll::Declined || poll == SignInPoll::Expired || poll == SignInPoll::Failed)
            {
                _noteProblem(L"the sign-in ended: " + error + L" (save the settings again, or press Sign in, for a new code)");
            }
            if (!wanted)
            {
                return; // a wanted sign-in replaces the one that waits (below)
            }
        }
        bool start = wanted;
        if (!start && !autoTried)
        {
            // One automatic code per Apply, and only when the app has no stored sign-in or Microsoft refused it: a code that
            // expires unseen is not renewed by itself (the status line says how to get a new one).
            {
                std::lock_guard lk{ _mtx };
                _autoSignInTried = true;
            }
            const std::wstring state = _app.StateText();
            start = !_app.HasStoredSignIn() || state.rfind(L"sign in again", 0) == 0;
        }
        if (start)
        {
            std::wstring error;
            if (_app.BeginSignIn(*http, error))
            {
                _noteProblem(L"");
            }
            else
            {
                _noteProblem(L"the sign-in could not start: " + error);
            }
        }
    }

    // ===== the legend ========================================================================================================

    std::vector<FleetLine> TeamsService::_fleetLines(size_t& more)
    {
        more = 0;
        TabColorMode mode = TabColorMode::WorkingDirectory;
        std::map<std::wstring, std::wstring> threadLinks;
        {
            std::lock_guard lk{ _mtx };
            mode = _colorMode;
            for (const auto& [sid, t] : _state.threads)
            {
                threadLinks[sid] = t.webUrl;
            }
        }
        DirColorIndex dirColors;
        try
        {
            dirColors = LoadDirColorIndex();
        }
        catch (...)
        {
            // Rule #18. Recovery: an empty index — every folder resolves to its automatic color this pass.
            LogSwallowedException(L"TeamsService::_fleetLines (dir colors)");
        }
        std::vector<std::pair<int64_t, FleetLine>> keyed;
        if (_registry)
        {
            // §15.11: the SHARED lean records (SharedLiveForCards) — a record nobody wrote since the board before is not copied
            // again. The card shape leaves out the queue and the transcript texts, which a board line never reads.
            for (const std::shared_ptr<const SessionInfo>& shared : _registry->SharedLiveForCards())
            {
                const SessionInfo& s = *shared;
                // D-C4: every Claude tab — an open session with a tab this run; Codex is not mirrored.
                if (!s.live || s.tabToken.empty() || s.kind != AgentKind::Claude)
                {
                    continue;
                }
                FleetLine line;
                line.title = s.title;
                line.state = s.state;
                try
                {
                    line.colorHex = ResolveSessionColorHex(mode, s, dirColors);
                }
                catch (...)
                {
                    // Rule #18. Recovery: no color square for this line.
                    LogSwallowedException(L"TeamsService::_fleetLines (color)");
                }
                if (const auto it = threadLinks.find(s.id); it != threadLinks.end())
                {
                    line.webUrl = it->second;
                }
                keyed.emplace_back(MostRecentSortKeyMs(s), std::move(line));
            }
        }
        // The most recent first: the side panel's MOST RECENT key, as the Telegram topics are ordered.
        std::stable_sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        std::vector<FleetLine> lines;
        lines.reserve((std::min)(keyed.size(), kLegendFleetMax));
        for (auto& entry : keyed)
        {
            if (lines.size() == kLegendFleetMax)
            {
                ++more;
                continue;
            }
            lines.push_back(std::move(entry.second));
        }
        return lines;
    }

    void TeamsService::_legendStep(int64_t nowMs, bool onlyPost)
    {
        TeamsConfig config;
        std::wstring legendId;
        bool posting = false;
        bool editQueued = false;
        int64_t retryAt = 0;
        int64_t lastEdit = 0;
        uint64_t boardHash = 0;
        bool canPost = false;
        bool canEdit = false;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            if (nowMs - _lastLegendBuildMs < kLegendBuildGapMs)
            {
                return;
            }
            _lastLegendBuildMs = nowMs;
            config = _config;
            legendId = _state.legendId;
            posting = _legendPosting;
            editQueued = _legendEditQueued;
            retryAt = _legendRetryAtMs;
            lastEdit = _lastLegendEditMs;
            boardHash = _legendBoardHash;
            canPost = !_postsBy.empty();
            canEdit = !_editsBy.empty();
            owner = _owner;
        }
        if (onlyPost && !legendId.empty())
        {
            return; // §15.3: while the start's checks run, a legend that is there is not touched (it may be another install's)
        }
        if (legendId.empty() ? (!canPost || posting || nowMs < retryAt) : (!canEdit || editQueued || nowMs - lastEdit < kLegendEditGapMs))
        {
            return; // nothing to do now (the board is built only when it could be sent)
        }
        size_t more = 0;
        const std::vector<FleetLine> lines = _fleetLines(more);
        // What decides an edit is the board itself, without its clock word: an unchanged fleet is never edited.
        const uint64_t hash = CardHash(kLegendSubject, BuildLegendHtml(lines, L"", more));
        if (!legendId.empty() && hash == boardHash)
        {
            return;
        }
        OutboxItem item;
        item.op = legendId.empty() ? GraphOp::Post : GraphOp::Edit;
        const std::wstring legendHtml = BuildLegendHtml(lines, ClockWord(nowMs), more);
        // ⚠ An edit carries the subject too: a PATCH without it clears the root's subject (TEAMS.md §15.4).
        item.body = BuildPostJson(legendHtml, kLegendSubject, AlertKind::None, owner);
        if (legendId.empty())
        {
            _rememberOwnPost(L"", legendHtml); // the new legend is never read as the owner's new post
            item.priority = OutboxPriority::Card;
            item.method = L"POST";
            item.path = ChannelMessagesPath(config.teamId, config.channelId);
            item.what = L"legend post";
            item.done = [this, hash](const GraphResult& r) { _onLegendPosted(r, hash); };
            {
                std::lock_guard lk{ _mtx };
                _legendPosting = true;
            }
        }
        else
        {
            item.priority = OutboxPriority::Legend;
            item.method = L"PATCH";
            item.path = MessagePath(config.teamId, config.channelId, legendId);
            item.rootId = legendId;
            item.what = L"legend edit";
            item.done = [this, hash, legendId](const GraphResult& r) { _onLegendEdited(r, hash, legendId); };
            {
                std::lock_guard lk{ _mtx };
                _legendEditQueued = true;
            }
        }
        _enqueue(std::move(item));
    }

    void TeamsService::_onLegendPosted(const GraphResult& r, uint64_t boardHash) noexcept
    {
        try
        {
            const int64_t now = TeamsNowMs();
            std::wstring id;
            int64_t writtenMs = 0;
            if (r.Ok())
            {
                id = r.body.StrAt(L"id");
                writtenMs = ParseGraphTimeMs(r.body.StrAt(L"createdDateTime")); // Graph's own time of the post (0 = not said)
            }
            bool postLease = false;
            {
                std::lock_guard lk{ _mtx };
                _legendPosting = false;
                if (!id.empty())
                {
                    _state.legendId = id;
                    _state.legendCreatedMs = writtenMs; // §15.3: of two legends posted at one moment, the older is the legend
                    _noteOwnPostLocked(id, L"", writtenMs); // the journal: Agentmaster's own post, never read as the owner's (§7.2)
                    _stateDirty = true;
                    _legendBoardHash = boardHash;
                    _lastLegendEditMs = now;
                    if (_hold == Hold::Checking && !_leaseDecided)
                    {
                        // §15.3: the channel had no legend and this install made it, so no lease is under it: this install
                        // takes the channel. Another install that did the same at the same moment is settled by the two
                        // legends' ages (_legendRival) and then by the newest lease.
                        _leaseDecided = true;
                        _hold = Hold::Working;
                        _pollNow = true;
                        postLease = true;
                    }
                    else if (_hold == Hold::Working && _leaseDecided)
                    {
                        postLease = true; // a new legend after the owner deleted the old one: the lease hangs under the legend
                    }
                }
                else
                {
                    _legendRetryAtMs = now + kLegendRetryMs;
                }
            }
            if (postLease)
            {
                _postLease();
                _cv.notify_all(); // the poll's wait ends: it may read now
            }
            if (!id.empty())
            {
                _log(L"[teams] the legend is posted (message " + id + L"): pin it in the channel");
                _noteProblem(L"");
            }
            else
            {
                _noteProblem(L"the legend could not be posted (" + (r.Ok() ? std::wstring{ L"the answer had no id" } : Describe(r)) + L")");
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_onLegendPosted");
        }
    }

    void TeamsService::_onLegendEdited(const GraphResult& r, uint64_t boardHash, const std::wstring& legendId) noexcept
    {
        try
        {
            bool gone = false;
            {
                std::lock_guard lk{ _mtx };
                if (_state.legendId != legendId)
                {
                    // The edit was of a post that is no longer the legend (§15.3: a second legend was folded while this edit
                    // was on its way). It says nothing about the legend that was adopted: that one's board is still to write.
                    return;
                }
                _legendEditQueued = false;
                _lastLegendEditMs = TeamsNowMs();
                if (r.Ok())
                {
                    _legendBoardHash = boardHash;
                }
                else if (r.httpStatus == 404)
                {
                    // The owner deleted the legend post: the next pass posts a new one.
                    _state.legendId.clear();
                    _state.legendCreatedMs = 0;
                    _stateDirty = true;
                    gone = true;
                }
            }
            if (gone)
            {
                _log(L"[teams] the legend post is gone (deleted?): a new one is posted");
            }
            else if (!r.Ok() && !r.aborted)
            {
                _noteProblem(L"the legend could not be edited (" + Describe(r) + L")");
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_onLegendEdited");
        }
    }

    // ===== the state =========================================================================================================

    void TeamsService::_housekeeping(int64_t nowMs) noexcept
    {
        try
        {
            std::vector<std::wstring> left; // the sessions whose rows leave the store in this pass
            {
                std::lock_guard lk{ _mtx };
                if (nowMs - _lastPruneMs >= kPruneGapMs)
                {
                    _lastPruneMs = nowMs;
                    if (PruneChannelState(_state, nowMs))
                    {
                        _stateDirty = true;
                    }
                    // §15.11: a closed session's row leaves 30 days after the session was found closed. Its thread stays
                    // in Teams; nothing of it is in flight (a closed thread is finished, or nothing could finish it).
                    left = DropExpiredClosedThreads(_state, nowMs);
                    for (const std::wstring& sessionId : left)
                    {
                        _runtime.erase(sessionId);
                    }
                    if (!left.empty())
                    {
                        _stateDirty = true;
                    }
                }
            }
            if (!left.empty())
            {
                _log(L"[teams] " + std::to_wstring(left.size()) + L" thread row(s) of sessions closed more than 30 days ago left the store (the threads stay in Teams)");
            }
            _saveState(false);
        }
        catch (...)
        {
            // Rule #18; recovery: the state stays dirty and the next pass saves it.
            LogSwallowedException(L"TeamsService::_housekeeping");
        }
    }

    bool TeamsService::_loadState()
    {
        TeamsConfig config;
        std::wstring file;
        {
            std::lock_guard lk{ _mtx };
            config = _config;
            file = _stateFile;
        }
        // The store's own guard: no save runs while the store is opened, and a store that an earlier try (or an earlier run
        // of this service, in a test) left open is closed first — its lock would make the open below read-only.
        std::lock_guard saveLk{ _saveMtx };
        _stateDb.reset();
        _stateDbResidue.reset();
        _stateWriteFailing = false;
        ChannelState state;
        state.teamId = config.teamId;
        state.channelId = config.channelId;
        std::vector<std::wstring> notes; // what the log says about the load, in order
        std::wstring unusable; // why the store cannot be used NOW ("" = it can)
        std::unique_ptr<Msg::StateDb> db;
        std::shared_ptr<const StateCompat::ResidueNode> residue;
        // Two rounds at most: the first may find a store that is damaged and set it aside; the second then makes a new one.
        for (int round = 0; round < 2 && !db && unusable.empty(); ++round)
        {
            std::wstring problem;
            bool damagedOnOpen = false;
            std::unique_ptr<Msg::StateDb> opened = Msg::StateDb::Open(file, true, problem, &damagedOnOpen);
            std::wstring why; // why THIS store is set aside (it is damaged); "" = it is not
            if (!opened)
            {
                if (!damagedOnOpen)
                {
                    // Only unavailable now (locked, unreadable, no folder): left exactly as it is, and tried again later.
                    unusable = L"it could not be opened (" + problem + L")";
                    break;
                }
                why = problem;
            }
            else if (opened->ReadOnly())
            {
                // Another process holds its lock, or its format is a newer build's: read by nobody here, written by nobody.
                unusable = L"it is read-only (" + opened->ReadOnlyReason() + L")";
                break;
            }
            else
            {
                std::wstring checkProblem;
                std::wstring readProblem;
                const bool sound = opened->QuickCheck(checkProblem);
                std::optional<json::Value> doc = sound ? opened->Read(readProblem) : std::nullopt;
                if (!sound)
                {
                    why = L"its check failed: " + checkProblem;
                }
                else if (!doc && !readProblem.empty())
                {
                    why = readProblem;
                }
                else if (!doc)
                {
                    db = std::move(opened); // a store that was made and never filled (a first start): an empty state for this channel
                }
                else if (StateCompat::FormatIsNewer(*doc, ChannelStateToJson(ChannelState{})))
                {
                    // PERSISTENCE.md §17's format guard on the document itself: a newer build's state is never saved over,
                    // and a build that cannot save does not work in the channel.
                    unusable = L"it holds a state of a newer format (version " + std::to_wstring(static_cast<long long>(doc->NumAt(StateCompat::kVersionKey))) +
                               L"): use the newer build";
                    break;
                }
                else
                {
                    std::optional<ChannelState> loaded = ChannelStateFromJson(*doc);
                    if (!loaded)
                    {
                        why = L"it holds no state document this build reads";
                    }
                    else if (loaded->teamId != config.teamId || loaded->channelId != config.channelId)
                    {
                        why = L"it holds another channel's state"; // two channels on one file name (8 hex characters of a hash)
                    }
                    else
                    {
                        state = std::move(*loaded);
                        residue = TeamsStateResidue(*doc);
                        db = std::move(opened);
                    }
                }
            }
            if (!db && unusable.empty())
            {
                // Damaged — found at the open, the check, the read or the parse. Its bytes are kept under another name
                // (Rule #16), and the next round makes a new store. The connection goes first: an open file cannot be renamed.
                if (opened)
                {
                    opened->Close();
                    opened.reset();
                }
                const std::wstring aside = SetStoreAside(file);
                if (aside.empty())
                {
                    unusable = L"it cannot be used (" + why + L") and could not be moved aside";
                    break;
                }
                notes.push_back(L"[teams] the state store could not be used (" + why + L"): it is kept aside as " + aside +
                                L", and a new one is made — this install's threads are looked for in the channel");
            }
        }
        if (!db && unusable.empty())
        {
            unusable = L"a new one could not be made after the old one was set aside";
        }
        for (const std::wstring& note : notes)
        {
            _log(note);
        }
        if (!unusable.empty())
        {
            // _noteProblem logs the line once (it logs a problem when its text changes), and the status line shows it.
            _noteProblem(L"the state store cannot be used: " + unusable + L". Nothing is posted or read until it can be (tried again every minute)");
            return false;
        }
        // §15.11: a run that ended while the channel was being read for this install's cards starts that read over.
        const bool readStartsOver = ResetForAdoption(state);
        const size_t rows = state.threads.size();
        _stateDb = std::move(db);
        _stateDbResidue = std::move(residue);
        {
            std::lock_guard lk{ _mtx };
            _state = std::move(state);
            _stateDirty = readStartsOver;
        }
        _log(L"[teams] the state store is open (" + file + L"): " + std::to_wstring(rows) + L" thread row(s)" +
             (readStartsOver ? std::wstring{ L"; the read of the channel for this install's cards starts over" } : std::wstring{}));
        return true;
    }

    void TeamsService::_saveState(bool force)
    {
        std::lock_guard saveLk{ _saveMtx };
        if (!_stateDb)
        {
            // No store is open: a service that was never started (the tests' own), a run before its load, or a store that
            // cannot be used now. Nothing is saved, and the state stays marked as changed.
            return;
        }
        json::Value doc;
        {
            std::lock_guard lk{ _mtx };
            if (!_stateDirty)
            {
                return;
            }
            const int64_t now = TeamsNowMs();
            if (!force && now - _lastSaveMs < kStateSaveGapMs)
            {
                return;
            }
            doc = ChannelStateToJson(_state);
            _stateDirty = false;
            _lastSaveMs = now;
        }
        // PERSISTENCE.md §17: what the stored document holds that this build does not understand goes back into the document
        // (a member the fresh one lacks, a value it wrote differently and did not change since), and the writer stamp leads it.
        std::shared_ptr<const StateCompat::ResidueNode> carried;
        if (_stateDbResidue)
        {
            StateCompat::ResidueNode stillCarried = StateCompat::ApplyResidue(doc, *_stateDbResidue);
            if (!stillCarried.empty())
            {
                carried = std::make_shared<const StateCompat::ResidueNode>(std::move(stillCarried));
            }
        }
        StateCompat::SetWriterStamp(doc, TeamsWriterStamp());
        // §15.11: only the rows whose text differs from what the store holds are written — the head, and the threads that
        // changed. DURABLE, always: a commit lost in a power cut would make the next run post a thread's lines, or run the
        // owner's reply, a second time; and a save comes at most every kStateSaveGapMs.
        const Msg::StateDbWriteResult written = _stateDb->Write(doc, true);
        if (!written.ok)
        {
            {
                std::lock_guard lk{ _mtx };
                _stateDirty = true; // the rows on disk are the last committed ones: the next pass saves again
            }
            _stateWriteFailing = true;
            // Logged when the text changes (_noteProblem), not at every pass of a store that stays unwritable.
            _noteProblem(L"the state store could not be written (" + written.error + L"): the change is saved again at the next pass");
            return;
        }
        _stateDbResidue = std::move(carried); // what this write carried is what the store holds that this build does not understand
        if (_stateWriteFailing)
        {
            _stateWriteFailing = false;
            std::lock_guard lk{ _mtx };
            if (_problem.rfind(L"the state store", 0) == 0)
            {
                _problem.clear(); // the store is written again
            }
        }
    }

    // ===== the outbox ========================================================================================================

    void TeamsService::_enqueue(OutboxItem item)
    {
        {
            std::lock_guard lk{ _mtx };
            // §15.3 / §15.4: an install that is silent, or that the channel's kind refused, writes nothing — a step that began
            // before the hold changed may still come here. Only the write that ends or settles the hold passes. A dropped
            // write's answer never comes (as at a stop): the hold's change cleared what waited for it.
            if ((_hold == Hold::Silent || _hold == Hold::NotPrivate) && !item.evenSilent)
            {
                return;
            }
            item.seq = ++_seq;
            _outbox.push_back(std::move(item));
        }
        _cv.notify_all();
    }

    void TeamsService::_requeue(OutboxItem item, int64_t notBeforeMs)
    {
        {
            std::lock_guard lk{ _mtx };
            if (_stopping)
            {
                return; // the stop drops the outbox anyway
            }
            if ((_hold == Hold::Silent || _hold == Hold::NotPrivate) && !item.evenSilent)
            {
                return; // as _enqueue: a silent install's retry is dropped too
            }
            item.notBeforeMs = notBeforeMs;
            _outbox.push_back(std::move(item)); // its seq is kept: it goes before the writes that came after it
        }
        _cv.notify_all();
    }

    std::vector<RefusedPair> TeamsService::_refusedNow(int64_t nowMs)
    {
        std::lock_guard lk{ _mtx };
        _refused.erase(std::remove_if(_refused.begin(), _refused.end(), [nowMs](const auto& entry) { return entry.second <= nowMs; }), _refused.end());
        std::vector<RefusedPair> pairs;
        pairs.reserve(_refused.size());
        for (const auto& entry : _refused)
        {
            pairs.push_back(entry.first);
        }
        return pairs;
    }

    std::vector<OutboxItem>::iterator TeamsService::_pickNextWrite(int64_t nowMs, int64_t& nextDueMs) noexcept
    {
        // The next write: among those whose wait is over, the lowest priority value, then the earliest arrival — but only a
        // lane's FIRST write may go: a thread's posts never overtake each other (a retry in back-off holds its lane).
        auto best = _outbox.end();
        nextDueMs = INT64_MAX;
        for (auto it = _outbox.begin(); it != _outbox.end(); ++it)
        {
            if (!it->lane.empty())
            {
                const bool behind = std::any_of(_outbox.begin(), _outbox.end(), [&it](const OutboxItem& other) {
                    return other.lane == it->lane && other.seq < it->seq;
                });
                if (behind)
                {
                    continue;
                }
            }
            if (it->notBeforeMs > nowMs)
            {
                nextDueMs = (std::min)(nextDueMs, it->notBeforeMs);
                continue;
            }
            if (best == _outbox.end() || it->priority < best->priority || (it->priority == best->priority && it->seq < best->seq))
            {
                best = it;
            }
        }
        return best;
    }

    void TeamsService::_sendLoop() noexcept
    {
        for (;;)
        {
            try
            {
                OutboxItem item;
                {
                    std::unique_lock lk{ _mtx };
                    for (;;)
                    {
                        if (_stopping)
                        {
                            return;
                        }
                        const int64_t now = TeamsNowMs();
                        int64_t nextDue = INT64_MAX;
                        const auto best = _pickNextWrite(now, nextDue);
                        if (best != _outbox.end() && now >= _nextSendMs)
                        {
                            item = std::move(*best);
                            _outbox.erase(best);
                            break;
                        }
                        // Sleep until the gap ends (a write is ready) or the first back-off ends; at most a second, so a stop or a
                        // clock change is seen.
                        const int64_t wakeAt = best != _outbox.end() ? _nextSendMs : nextDue;
                        int64_t waitMs = 1000;
                        if (wakeAt != INT64_MAX)
                        {
                            waitMs = (std::max)(int64_t{ 1 }, (std::min)(int64_t{ 1000 }, wakeAt - now));
                        }
                        _cv.wait_for(lk, std::chrono::milliseconds(waitMs));
                    }
                }
                _sendOne(std::move(item));
            }
            catch (...)
            {
                // Rule #18; recovery: this write is lost (logged), the loop goes on after a pause.
                LogSwallowedException(L"TeamsService::_sendLoop");
                try
                {
                    std::unique_lock lk{ _mtx };
                    _cv.wait_for(lk, std::chrono::milliseconds(1000), [this] { return _stopping; });
                }
                catch (...)
                {
                    LogSwallowedException(L"TeamsService::_sendLoop (pause)");
                }
            }
        }
    }

    void TeamsService::_sendOne(OutboxItem item) noexcept
    {
        try
        {
            std::shared_ptr<GraphClient> http;
            bool useCli = false;
            {
                std::lock_guard lk{ _mtx };
                http = _http;
                useCli = _config.useAzureCli;
            }
            if (!http)
            {
                return; // stopping
            }
            // A post that was found in the channel after its answer was lost: said once, recorded as answered (a later look
            // for another post with the same words must not take it), and handed to the write's own answer.
            const auto answerWithFound = [this, &item](const GraphResult& found) {
                const std::wstring id = found.body.StrAt(L"id");
                _log(L"[teams] " + item.what + L": its answer was lost, and the post is in the channel (message " + id + L"): it is not sent again");
                _noteAnsweredPost(id);
                if (item.done)
                {
                    item.done(found);
                }
            };
            if (item.lookBeforeRetry)
            {
                // §15.10: the try before this one got no answer that says whether Graph stored the post. A second POST would
                // be a second message in the channel, so the place it goes to is read first.
                GraphResult found;
                const SentPostLook look = _lookForSentPost(*http, item, found);
                if (look == SentPostLook::Found)
                {
                    answerWithFound(found);
                    return;
                }
                if (look == SentPostLook::CouldNotLook)
                {
                    // A reader is there, and its read failed too: nothing is known, so nothing is sent now. The look counts as
                    // an attempt, and is made again after the back-off.
                    ++item.attempts;
                    if (item.attempts < kMaxSendAttempts)
                    {
                        const int64_t until = TeamsNowMs() + RetryBackoffMs(item.attempts);
                        _requeue(std::move(item), until);
                        return;
                    }
                    _log(L"[teams] " + item.what + L" given up after " + std::to_wstring(item.attempts) + L" attempts (the channel could not be read to see whether the post is there)");
                    if (item.done)
                    {
                        GraphResult lost;
                        lost.transportFailed = true;
                        lost.description = L"no answer, and the channel could not be read to see whether the post is there";
                        item.done(lost);
                    }
                    return;
                }
                item.lookBeforeRetry = false; // it is not there: this try is the post's send
            }
            const SourceTokens tokens = _sourceTokens(*http, useCli);
            const std::optional<size_t> source = PickTokenFor(item.op, tokens.views, _refusedNow(TeamsNowMs()));
            if (!source && !item.lane.empty())
            {
                // A thread's content (a reply, a root) waits in its lane for a token (a refresh that failed, a sign-in under
                // way): dropping it would lose a message, and its lane keeps the order.
                _noteProblem(L"nothing can " + std::wstring{ GraphOpWord(item.op) } + L" now: the thread's posts wait");
                const int64_t until = TeamsNowMs() + kNoTokenWaitMs;
                _requeue(std::move(item), until);
                return;
            }
            if (!source)
            {
                // No token can make this kind of call (§4.2): the feature degrades, and the caller hears it at once.
                GraphResult none;
                none.transportFailed = true;
                none.refused = true;
                none.description = L"no token can " + std::wstring{ GraphOpWord(item.op) };
                _noteProblem(L"nothing can " + std::wstring{ GraphOpWord(item.op) } + L" now (" + item.what + L")");
                if (item.done)
                {
                    item.done(none);
                }
                return;
            }
            const AccessToken& token = *source == kAppSource ? *tokens.app : *tokens.cli;
            if (item.op == GraphOp::Post && item.sendBeganMs == 0)
            {
                // §15.10: a message that Graph wrote before this moment cannot be this post (FindSentPost). Graph's clock,
                // since the message's own time is Graph's.
                item.sendBeganMs = _graphNowMs();
            }
            const GraphResult r = http->Call(item.method, item.path, token.token, item.body.type == json::Value::Type::Null ? nullptr : &item.body, item.what);
            _noteServerClock(r); // §15.5: every answer of Graph's tells its clock
            {
                std::lock_guard lk{ _mtx };
                _nextSendMs = TeamsNowMs() + kSendGapMs; // §6.5: one write per 1.2 s for the whole channel, failures included
            }
            if (r.aborted)
            {
                return; // the stop: nobody waits for the answer any more
            }
            if (r.Ok())
            {
                {
                    // A write went out: a "nothing can …" problem of a missing token is over.
                    std::lock_guard lk{ _mtx };
                    if (_problem.rfind(L"nothing can", 0) == 0)
                    {
                        _problem.clear();
                    }
                    if (!item.rootId.empty())
                    {
                        // §15.8: the delta lists this thread at the next poll BECAUSE of this write. A read that then shows
                        // nothing new is explained, and is not made a second time.
                        _threadWriteEndedMs[item.rootId] = TeamsNowMs();
                    }
                }
                if (item.op == GraphOp::Post)
                {
                    _noteAnsweredPost(r.body.StrAt(L"id")); // §15.10: this message is THIS post's, whatever another post says
                }
            }
            if (r.httpStatus == 401 && !item.renewedToken)
            {
                // The token was refused (revoked, or expired early): that source renews it, and the write goes again at once.
                if (*source == kAppSource)
                {
                    _app.Forget();
                }
                else
                {
                    _cli->Forget();
                }
                item.renewedToken = true;
                _requeue(std::move(item), 0);
                return;
            }
            if (r.httpStatus == 403)
            {
                // This source may not make this kind of call (§4.2): the router skips the pair for 30 minutes, and the write goes
                // once to the other source when it can make it.
                {
                    std::lock_guard lk{ _mtx };
                    _refused.emplace_back(RefusedPair{ *source, item.op }, TeamsNowMs() + kRefusedForMs);
                }
                _log(L"[teams] " + std::wstring{ SourceLogName(*source) } + L" may not " + GraphOpWord(item.op) + L" (403): the router skips it for 30 minutes");
                if (!item.triedOtherSource)
                {
                    const auto next = PickTokenFor(item.op, tokens.views, _refusedNow(TeamsNowMs()));
                    if (next && *next != *source)
                    {
                        item.triedOtherSource = true;
                        _requeue(std::move(item), 0);
                        return;
                    }
                }
            }
            else if (r.httpStatus == 429)
            {
                // Throttled: the whole channel waits Retry-After, and this write keeps its place.
                const int64_t until = TeamsNowMs() + ThrottleWaitMs(r.retryAfterSec);
                {
                    std::lock_guard lk{ _mtx };
                    _nextSendMs = (std::max)(_nextSendMs, until);
                }
                _requeue(std::move(item), until);
                return;
            }
            else if (r.Retryable())
            {
                // No answer at all, or a 5xx (a 429 went the other way above): for a message POST that says nothing about
                // whether Graph stored it — a timeout, a sleep of the PC and a gateway's error can all follow a stored
                // post. So the next try looks first (§15.10). An edit and an emoji are simply sent again: a second one
                // changes nothing.
                ++item.attempts;
                item.lookBeforeRetry = item.op == GraphOp::Post;
                if (item.attempts < kMaxSendAttempts)
                {
                    const int64_t until = TeamsNowMs() + RetryBackoffMs(item.attempts);
                    _requeue(std::move(item), until);
                    return;
                }
                if (item.lookBeforeRetry)
                {
                    // The last try may have stored the post too: one more look before the write is given up, so that a
                    // caller that would post again (a thread's root, the legend) does not make a second one.
                    GraphResult found;
                    if (_lookForSentPost(*http, item, found) == SentPostLook::Found)
                    {
                        answerWithFound(found);
                        return;
                    }
                }
                _log(L"[teams] " + item.what + L" given up after " + std::to_wstring(item.attempts) + L" attempts (" + Describe(r) + L")");
            }
            if (item.done)
            {
                item.done(r);
            }
        }
        catch (...)
        {
            // Rule #18; recovery: this write is lost (its answer never comes; the step that queued it tries again on its own
            // schedule: the legend's flags are reset by the next start, and the threads' content is read again from the
            // committed cursor at the next start).
            LogSwallowedException(L"TeamsService::_sendOne");
        }
    }

    TeamsService::SentPostLook TeamsService::_lookForSentPost(GraphClient& http, const OutboxItem& item, GraphResult& found)
    {
        const uint64_t fingerprint = PostFingerprintOfBody(item.body);
        if (fingerprint == 0)
        {
            return SentPostLook::NotThere; // no letter or digit to know the post by: it is sent again, as before §15.10
        }
        TeamsConfig config;
        std::wstring ownerId;
        {
            std::lock_guard lk{ _mtx };
            config = _config;
            ownerId = _owner.id;
        }
        // A reply is looked for among its thread's newest replies; a root (a thread's card, the legend, the Search root)
        // among the channel's newest roots — Graph lists the channel's messages by the last change of each thread, so a
        // root posted moments ago is on the first page.
        const bool wantRoot = item.rootId.empty();
        const std::wstring place = wantRoot ? ChannelMessagesPath(config.teamId, config.channelId) : RepliesPath(config.teamId, config.channelId, item.rootId);
        std::wstring link = place + L"?$top=" + std::to_wstring(kRepliesPerRead);
        const std::wstring what = L"look for " + item.what;
        const int pages = wantRoot ? kSentRootLookPages : 1;
        for (int pageNumber = 1; pageNumber <= pages; ++pageNumber)
        {
            GraphResult r;
            if (!_readGet(http, link, what, r))
            {
                // No source can read (an install that only posts: a mirror, §15.3). Nothing can tell, so the post is sent again.
                return SentPostLook::NotThere;
            }
            if (!r.Ok())
            {
                // A 404 is the thread that is gone (the send answers the same, and its own handler deals with it); a 401 or
                // a 403 is a reader that may not read now. In both nothing can be learned by asking again, so the post is
                // sent. Anything else — no answer, a 429, a 5xx, the stop — is "not now": the look is made again.
                const bool cannotTell = r.httpStatus == 404 || r.httpStatus == 401 || r.httpStatus == 403;
                return cannotTell ? SentPostLook::NotThere : SentPostLook::CouldNotLook;
            }
            {
                std::lock_guard lk{ _mtx };
                if (const json::Value* message = FindSentPost(r.body, ownerId, fingerprint, item.sendBeganMs, _answeredPostMs, wantRoot))
                {
                    found = GraphResult{};
                    found.httpStatus = 201; // what the POST itself would have answered
                    found.serverDateMs = r.serverDateMs;
                    found.body = *message;
                    return SentPostLook::Found;
                }
            }
            link = r.body.StrAt(L"@odata.nextLink");
            if (link.empty())
            {
                break; // the last page: the post is not in the channel
            }
        }
        return SentPostLook::NotThere;
    }

    void TeamsService::_noteAnsweredPost(const std::wstring& messageId) noexcept
    {
        if (messageId.empty())
        {
            return;
        }
        try
        {
            const int64_t now = TeamsNowMs();
            std::lock_guard lk{ _mtx };
            if (_answeredPostMs.size() >= kAnsweredPostsMax)
            {
                // Old entries leave when the list is full: a look only ever asks about the last minutes.
                for (auto it = _answeredPostMs.begin(); it != _answeredPostMs.end();)
                {
                    if (now - it->second > kAnsweredPostKeepMs)
                    {
                        it = _answeredPostMs.erase(it);
                    }
                    else
                    {
                        ++it;
                    }
                }
                if (_answeredPostMs.size() >= kAnsweredPostsMax)
                {
                    // Not possible at the send gap (fewer than the bound fit into the keep time); a belt, so the list is
                    // bounded whatever the pacing becomes. A look then has less to rule out for a few minutes.
                    _answeredPostMs.clear();
                }
            }
            _answeredPostMs[messageId] = now;
        }
        catch (...)
        {
            // Rule #18. Recovery: this id is not in the list, so a later look for another post with the same words could
            // take this message for it — and that post would then not be sent.
            LogSwallowedException(L"TeamsService::_noteAnsweredPost");
        }
    }

    // ===== a lost store's threads found again (§15.11) ========================================================================

    bool TeamsService::_noteCard(const InboundMessage& root)
    {
        std::lock_guard lk{ _mtx };
        if (IsSearchRoot(root, _owner.id))
        {
            // The state's own Search root never comes here (_onChangedRoot handles it first): this is another one. While the
            // channel is read for what this install posted, the YOUNGEST one is kept, to be the Search thread of a state
            // that knows none.
            if (_state.adopting && _state.searchId.empty() && (_searchCandidateId.empty() || root.createdMs >= _searchCandidateMs))
            {
                _searchCandidateId = root.id;
                _searchCandidateMs = root.createdMs;
            }
            return true;
        }
        const std::optional<CardFooter> footer = OwnCardFooter(root, _owner.id, _install.id);
        if (!footer)
        {
            return false; // not a card of this install's: the caller goes on (the owner's new post, another tool's root)
        }
        if (_state.adopting)
        {
            NoteAdoptCandidate(_adoptCandidates, *footer, root);
        }
        return true;
    }

    void TeamsService::_adoptStep()
    {
        if (!_registry)
        {
            return;
        }
        // Asked with no lock of the service's held (the registry has its own).
        const size_t knownSessions = _registry->Count();
        std::map<std::wstring, AdoptCandidate> candidates;
        {
            std::lock_guard lk{ _mtx };
            if (_adoptCandidates.empty() || _state.adopting)
            {
                return; // nothing was found, or the channel is still being read: a younger card of a session may still come
            }
            // A look costs a list of every session id. It is made when the read has just ended, when a session with no
            // thread asked for its card, and when the registry's size changed (the fleet loads after the connector starts,
            // so a card can be found before its session is known).
            if (!_adoptDue && knownSessions == _adoptSeenCount)
            {
                return;
            }
            _adoptDue = false;
            _adoptSeenCount = knownSessions;
            candidates = _adoptCandidates; // a copy: the registry is asked below with no lock held
        }
        const std::map<std::wstring, PrefixMatch> index = SessionPrefixIndex(_registry->Ids());
        // Which of the sessions the cards name have an open tab now.
        std::vector<std::wstring> named;
        for (const auto& candidate : candidates)
        {
            const auto match = index.find(candidate.first);
            if (match != index.end() && match->second.count == 1)
            {
                named.push_back(match->second.id);
            }
        }
        std::set<std::wstring> openSessions;
        for (const SessionHeadline& headline : _registry->HeadlinesOf(named))
        {
            if (headline.live)
            {
                openSessions.insert(headline.id);
            }
        }
        const int64_t graphNow = _graphNowMs();
        std::vector<std::wstring> adopted; // the sessions that took a card back
        size_t dropped = 0;
        {
            std::lock_guard lk{ _mtx };
            for (const auto& candidate : candidates)
            {
                const std::wstring& prefix = candidate.first;
                const AdoptCandidate& card = candidate.second;
                const auto still = _adoptCandidates.find(prefix);
                if (still == _adoptCandidates.end() || still->second.rootId != card.rootId)
                {
                    continue; // the poll thread replaced it meanwhile (a younger card): the next look takes that one
                }
                const auto match = index.find(prefix);
                AdoptFacts facts;
                facts.sessionsWithPrefix = match == index.end() ? 0 : match->second.count;
                const std::wstring sessionId = facts.sessionsWithPrefix == 1 ? match->second.id : std::wstring{};
                // "Has a thread" also while a root of its own is on its way: that post's answer makes the session's row,
                // and a card taken back now would be replaced by it.
                const auto runtime = sessionId.empty() ? _runtime.end() : _runtime.find(sessionId);
                facts.sessionHasThread = !sessionId.empty() && (_state.threads.count(sessionId) > 0 || (runtime != _runtime.end() && runtime->second.rootPosting));
                facts.sessionOpen = !sessionId.empty() && openSessions.count(sessionId) > 0;
                facts.cardChangedMs = card.changedMs > 0 ? card.changedMs : card.createdMs;
                facts.graphNowMs = graphNow;
                const AdoptVerdict verdict = DecideAdoption(facts);
                if (verdict == AdoptVerdict::Wait)
                {
                    continue; // its session is not known yet, or is closed and the card is old: looked at again later in this run
                }
                // A root that is some thread's root already is never given to a second session.
                const bool rootTaken = std::any_of(_state.threads.begin(), _state.threads.end(), [&card](const auto& entry) { return entry.second.rootId == card.rootId; });
                if (verdict == AdoptVerdict::Adopt && !rootTaken)
                {
                    _state.threads[sessionId] = AdoptedThread(sessionId, card, graphNow);
                    _stateDirty = true;
                    _runtime.erase(sessionId); // a fresh runtime: nothing of this thread is in flight
                    adopted.push_back(sessionId);
                }
                else
                {
                    ++dropped;
                }
                _adoptCandidates.erase(still);
            }
        }
        if (!adopted.empty() || dropped > 0)
        {
            std::wstring line = L"[teams] " + std::to_wstring(adopted.size()) + L" card(s) found in the channel are their sessions' threads again";
            for (size_t k = 0; k < adopted.size() && k < 8; ++k)
            {
                line += (k == 0 ? L": " : L", ") + ShortId(adopted[k]);
            }
            if (adopted.size() > 8)
            {
                line += L", …";
            }
            if (dropped > 0)
            {
                line += L"; " + std::to_wstring(dropped) + L" left alone (the session has a thread, or two sessions share the card's characters)";
            }
            _log(line);
        }
    }

    bool TeamsService::_mirrorFromEnd(const std::wstring& sessionId, const std::wstring& path)
    {
        const int64_t size = FileSizeOf(path);
        if (size < 0)
        {
            return false; // the transcript is not there now: the mark stays, and the next look asks again
        }
        // The end of the last COMPLETE line: a tail is read, and a longer one when it holds no line break (one line can be
        // megabytes long). With no line break in the largest window, the cursor is the file's end: the rest of that one
        // line, when claude has written it, reads as a line that cannot be parsed, and is skipped.
        int64_t cursor = size;
        for (int64_t window = 64 * 1024;; window *= 4)
        {
            const int64_t from = (std::max)(int64_t{ 0 }, size - window);
            const std::string tail = ReadFileRange(path, from, size);
            if (tail.size() < static_cast<size_t>(size - from))
            {
                return false; // the file shrank or cannot be read now: the next look asks again
            }
            const int64_t after = OffsetAfterLastLineBreak(tail, from);
            if (after >= 0)
            {
                cursor = after;
                break;
            }
            if (from == 0)
            {
                cursor = 0; // the whole file is one line that is still being written: it is read when it is complete
                break;
            }
            if (window >= kWindowMaxBytes)
            {
                break; // cursor = the file's end (above)
            }
        }
        std::lock_guard lk{ _mtx };
        const auto it = _state.threads.find(sessionId);
        if (it == _state.threads.end())
        {
            return false; // the thread went meanwhile
        }
        if (it->second.mirrorFromEnd)
        {
            it->second.transcriptOffset = cursor;
            it->second.mirrorFromEnd = false;
            _stateDirty = true;
            ThreadRuntime& rt = _runtime[sessionId];
            rt.readOffset = -1; // the live mirror reads from the row's cursor
            rt.followCaughtUp = false;
        }
        return true;
    }

    // ===== the threads (§5, §6) ==============================================================================================

    void TeamsService::_threadsStep(int64_t nowMs)
    {
        bool canPost = false;
        bool canEdit = false;
        bool adoptHold = false;
        TabColorMode mode = TabColorMode::WorkingDirectory;
        int64_t grace = 0;
        {
            std::lock_guard lk{ _mtx };
            if (nowMs - _lastThreadsStepMs < kThreadsStepGapMs)
            {
                return;
            }
            _lastThreadsStepMs = nowMs;
            canPost = !_postsBy.empty();
            canEdit = !_editsBy.empty();
            mode = _colorMode;
            grace = _idleGraceMs;
            // §15.11: while the channel is read for this install's cards, no NEW thread is posted — a session whose card
            // the read has not listed yet would get a second thread. Bounded: a read that cannot finish (the reader is
            // gone) must not keep new sessions without a thread for good.
            adoptHold = _state.adopting && nowMs - _startedMs < kAdoptHoldMaxMs;
        }
        if (!canPost || !_registry)
        {
            return; // nothing can be posted yet: the threads wait for a token (the transcript cursors keep their place)
        }
        // §15.11: the cards that read found become their sessions' threads — before the loop below asks which session has none.
        _adoptStep();
        if (nowMs - _dirColorsAtMs >= kDirColorsGapMs)
        {
            _dirColorsAtMs = nowMs;
            try
            {
                _dirColors = LoadDirColorIndex();
            }
            catch (...)
            {
                // Rule #18. Recovery: the last index stays (or none: every folder's automatic color).
                LogSwallowedException(L"TeamsService::_threadsStep (dir colors)");
            }
        }
        const auto colorOf = [this, mode](const SessionInfo& s) {
            try
            {
                return ResolveSessionColorHex(mode, s, _dirColors);
            }
            catch (...)
            {
                // Rule #18. Recovery: no color square for this session this pass.
                LogSwallowedException(L"TeamsService::_threadsStep (color)");
                return std::wstring{};
            }
        };
        std::set<std::wstring> live;
        bool stateChanged = false;
        const int64_t dayKey = Msg::TgDayKey(nowMs); // the local day: at midnight a card's "since" gains its date
        // §15.11: the registry's SHARED lean records (SharedLiveForScan) — one object per open session, made again only after
        // a write. No record is copied for this pass, and a record that is the same OBJECT as at the pass before was not
        // written since: its card, once found settled, is not built again (ThreadRuntime::cardSettledRecord). The lean
        // records keep their OPEN prompts (the card counts the pending ones) and leave out the texts nothing here reads
        // (SessionRegistry.h SnapshotLiveForScan's contract).
        for (const std::shared_ptr<const SessionInfo>& shared : _registry->SharedLiveForScan())
        {
            const SessionInfo& s = *shared;
            if (s.kind != AgentKind::Claude)
            {
                continue; // D-C4: Claude Code tabs (a Codex rollout is not a transcript the mirror reads)
            }
            live.insert(s.id);
            try
            {
                const std::wstring color = colorOf(s);
                bool hasThread = false;
                bool launching = false;
                bool wanted = false;
                bool cardSettled = false;
                bool cardWaits = false;
                uint64_t notesGen = 0; // §15.12: which generation of the shown notes this pass's card is built from
                {
                    std::lock_guard lk{ _mtx };
                    hasThread = _state.threads.count(s.id) > 0;
                    notesGen = _notesGen;
                    // §15.11: a card of this session's was found in the channel and is not its thread yet (the registry
                    // learned of the session after the last look): the next pass's look takes it back, so no root is
                    // posted for the session in this one.
                    cardWaits = !hasThread && _adoptCandidates.count(s.id.substr(0, 8)) > 0;
                    if (cardWaits)
                    {
                        _adoptDue = true;
                    }
                    // §9.1: a session the owner's new post asked for, whose answer the tick has not settled yet: that post
                    // becomes its thread (set before the ask, and swapped for the thread under this same lock).
                    launching = !hasThread && _launching.count(s.id) > 0;
                    // §8 🔀: a fork the owner asked for here gets its thread whatever Telegram's rule says (once it has one,
                    // the wish is done).
                    wanted = !hasThread && _wantThread.count(s.id) > 0;
                    if (hasThread)
                    {
                        ThreadRuntime& rt = _runtime[s.id];
                        // §15.10: seen open in this run — when it leaves the open set from now on, the owner closed it (a
                        // session that was not seen open yet may only wait for its window to re-home its tab).
                        rt.seenOpen = true;
                        if (Thread& thread = _state.threads[s.id]; thread.closedShownMs != 0 || thread.closedAtMs != 0)
                        {
                            // Open again: its thread is followed again, a later close is finished again, and the row's 30
                            // days (§15.11) count from that close.
                            thread.closedShownMs = 0;
                            thread.closedAtMs = 0;
                            _stateDirty = true;
                        }
                        _wantThread.erase(s.id);
                        // D-C14: a session's state change makes one poll soon. A turn that ended, a question, an approval:
                        // the owner may answer in Teams within seconds, or acted there already. A session's first pass is
                        // no change (a start must not poll once per session).
                        if (rt.pollStateSeen && rt.pollState != s.state)
                        {
                            stateChanged = true;
                        }
                        rt.pollState = s.state;
                        rt.pollStateSeen = true;
                        // §15.11: every input of the card is what it was when the card was found settled.
                        // §15.12: the session's note is an input of the card that is not in its record — the shown notes'
                        // generation stands for it (a note written anywhere moves it, and every card is looked at once more).
                        cardSettled = rt.cardSettledRecord == shared && rt.cardSettledColor == color && rt.cardSettledDayKey == dayKey &&
                                      rt.cardSettledCanEdit == canEdit && rt.cardSettledNotesGen == notesGen;
                    }
                }
                if (!hasThread)
                {
                    // Not while the channel is read for this install's cards, and not for a session whose card waits to be
                    // taken back (§15.11): either would make a second thread.
                    if (!adoptHold && !cardWaits && !launching && (QualifiesForThread(s, nowMs, grace) || (wanted && s.live)))
                    {
                        _postRoot(s, color, nowMs);
                    }
                    continue;
                }
                if (!cardSettled && _cardStep(s, color, nowMs, canEdit) == CardStepResult::Settled)
                {
                    // Remembered with what it was built from. Not while an edit of the card is still on its way (an edit that
                    // was queued before the editor was lost): its answer makes the step look again.
                    std::lock_guard lk{ _mtx };
                    ThreadRuntime& rt = _runtime[s.id];
                    if (!rt.cardEditQueued)
                    {
                        rt.cardSettledRecord = shared;
                        rt.cardSettledColor = color;
                        rt.cardSettledDayKey = dayKey;
                        rt.cardSettledCanEdit = canEdit;
                        // The generation taken BEFORE the card was built: a note that changed while it was built leaves
                        // this mark behind the shown notes, and the next pass builds the card again.
                        rt.cardSettledNotesGen = notesGen;
                    }
                }
                // The transcript before the approval notice: a question posted in this pass is the moment's one alert.
                _mirrorStep(s, nowMs);
                _approvalStep(s, nowMs);
            }
            catch (...)
            {
                // Rule #18; recovery: this session's pass is lost, the others go on, and the next pass tries it again.
                LogSwallowedException(L"TeamsService::_threadsStep (session)");
            }
        }
        // Threads whose session is not in the open set. A CLOSED one (§15.10, ThreadSessionIsClosed) is finished: its
        // transcript is mirrored to its end (the session rests, so a held text is its final reply) and its card is brought up
        // to date once ("closed"). After that its row says so (Thread::closedShownMs) and it is not visited again.
        std::vector<std::pair<std::wstring, bool>> notOpen; // (session, it was seen open in this run)
        int64_t sinceStartMs = 0;
        {
            std::lock_guard lk{ _mtx };
            if (stateChanged)
            {
                _pollSoon = true; // the poll's wait ends kPollHotMs after the poll before it at the latest (_pollLoop)
            }
            sinceStartMs = nowMs - _startedMs;
            for (const auto& entry : _state.threads)
            {
                if (live.count(entry.first) > 0 || entry.second.closedShownMs != 0)
                {
                    continue; // open; or closed and finished, which costs nothing from then on
                }
                const auto rt = _runtime.find(entry.first);
                notOpen.emplace_back(entry.first, rt != _runtime.end() && rt->second.seenOpen);
            }
        }
        if (stateChanged)
        {
            _cv.notify_all(); // the poll thread looks at its wait again
        }
        size_t windowsRestoring = 0;
        if (!notOpen.empty() && _hooks.windowsRestoring && sinceStartMs < kStartupCloseHoldCapMs)
        {
            try
            {
                windowsRestoring = _hooks.windowsRestoring();
            }
            catch (...)
            {
                // Rule #18. Recovery: no window counts as restoring, so the hold is its least time alone.
                LogSwallowedException(L"TeamsService::_threadsStep (windowsRestoring)");
            }
        }
        for (const auto& [sid, seenOpen] : notOpen)
        {
            try
            {
                // At an app start every session reads "not open" until its window has re-homed its tabs: a thread whose
                // session was not seen open in this run is left alone inside the start-up hold. Without it the first pass of
                // every start would edit every card to "closed", and the next minute edit it back.
                ClosedThreadFacts facts;
                facts.seenOpenThisRun = seenOpen;
                facts.sinceStartMs = sinceStartMs;
                facts.windowsRestoring = windowsRestoring;
                if (!ThreadSessionIsClosed(facts))
                {
                    continue;
                }
                // PERSISTENCE.md §16: a session whose tab could not be made at this start is held by its window, not closed.
                // Asked only for a session that would count as closed otherwise.
                if (_hooks.sessionHeld && _hooks.sessionHeld(sid))
                {
                    continue;
                }
                {
                    // §15.11: found closed — the row's 30 days in the store count from here (an open session clears the
                    // time again). Set before the finish below, which a card that cannot be edited may never reach.
                    std::lock_guard lk{ _mtx };
                    if (const auto it = _state.threads.find(sid); it != _state.threads.end() && it->second.closedAtMs == 0)
                    {
                        it->second.closedAtMs = nowMs;
                        _stateDirty = true;
                    }
                }
                bool finished = true; // a session the registry no longer knows: its card stays as it is
                if (const auto record = _registry->Get(sid))
                {
                    const bool mirrorAtRest = _mirrorStep(*record, nowMs);
                    // The card is done when no edit is due or on its way: it says "closed", or what still differs is not
                    // worth a call for a closed session (DecideCardStep).
                    const bool cardDone = _cardStep(*record, colorOf(*record), nowMs, canEdit) != CardStepResult::Pending;
                    finished = mirrorAtRest && cardDone;
                }
                if (finished)
                {
                    std::lock_guard lk{ _mtx };
                    if (const auto it = _state.threads.find(sid); it != _state.threads.end())
                    {
                        it->second.closedShownMs = nowMs;
                        _stateDirty = true;
                    }
                    _runtime.erase(sid); // nothing of it is in flight any more; a session opened again gets a fresh one
                }
            }
            catch (...)
            {
                // Rule #18; recovery: the next pass tries this closed session again.
                LogSwallowedException(L"TeamsService::_threadsStep (closed session)");
            }
        }
        // The prompts sent from Teams: each one's status emoji follows its queue entry (👀 → 👨‍💻 → 👌).
        _trackStep(nowMs);
    }

    void TeamsService::_postRoot(const SessionInfo& s, const std::wstring& colorHex, int64_t nowMs)
    {
        TeamsConfig config;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            ThreadRuntime& rt = _runtime[s.id];
            if (rt.rootPosting || nowMs < rt.rootRetryAtMs)
            {
                return;
            }
            rt.rootPosting = true;
            config = _config;
            owner = _owner;
        }
        // As in the card's step: a clock that is never behind the session's own stamps, so the card says since when.
        CardFacts facts = CardFactsFromSession(s, colorHex, (std::max)(nowMs, Msg::CardStateSinceMs(s)));
        // §15.11: the card's last line names this install and the session — by it a store that was lost finds this thread again.
        facts.footer = CardFooterText(_install, s.id);
        // §15.12: the session's note under the title, from the session's first card on (read from the store here, once).
        facts.note = _noteForCard(s.id);
        // §15.10: the card's face — what the thread's row records once Graph took the post. A new thread's card has
        // nothing remembered, so its place facts are the session's own.
        CardFace face;
        face.place = Msg::CardPlaceFactsOf(s);
        ApplyCardPlace(facts, face.place);
        face.subject = CardSubject(s.state, colorHex, facts.title);
        const std::wstring html = BuildCardHtml(facts);
        face.hash = CardHash(face.subject, html);
        face.factsHash = CardFactsHash(facts);
        OutboxItem item;
        item.priority = OutboxPriority::Card;
        item.op = GraphOp::Post;
        item.method = L"POST";
        item.path = ChannelMessagesPath(config.teamId, config.channelId);
        item.body = BuildPostJson(html, face.subject, AlertKind::None, owner);
        item.what = L"thread for " + s.id.substr(0, 8);
        // In the session's lane: nothing of the thread can go before its root anyway (its replies need the root's id).
        item.lane = s.id;
        _rememberOwnPost(L"", html); // never read as the owner's new post, even before its answer journals it
        const std::wstring sid = s.id;
        item.done = [this, sid, face](const GraphResult& r) { _onRootPosted(r, sid, face); };
        _enqueue(std::move(item));
    }

    void TeamsService::_onRootPosted(const GraphResult& r, const std::wstring& sessionId, const CardFace& face) noexcept
    {
        try
        {
            const int64_t now = TeamsNowMs();
            std::wstring id;
            std::wstring url;
            int64_t rootWrittenMs = 0;
            if (r.Ok())
            {
                id = r.body.StrAt(L"id");
                url = r.body.StrAt(L"webUrl");
                rootWrittenMs = ParseGraphTimeMs(r.body.StrAt(L"createdDateTime")); // Graph's own time of the root (0 = not said)
            }
            {
                std::lock_guard lk{ _mtx };
                ThreadRuntime& rt = _runtime[sessionId];
                rt.rootPosting = false;
                if (id.empty())
                {
                    rt.rootRetryAtMs = now + kRootRetryMs;
                }
                else
                {
                    Thread t;
                    t.sessionId = sessionId;
                    t.rootId = id;
                    t.webUrl = url;
                    RecordCardFace(t, face); // Graph took the root: this is what the thread shows (§15.10)
                    t.createdMs = now;
                    t.lastCardEditMs = now;
                    // §15.8: the thread's floor is its own start — no reply under a root is older than the root.
                    t.floorMs = rootWrittenMs;
                    _state.threads[sessionId] = std::move(t);
                    // The journal: the root is Agentmaster's own post — the poll never reads it as the owner's new session (§7.2).
                    _noteOwnPostLocked(id, L"", rootWrittenMs);
                    _stateDirty = true;
                    _threadWriteEndedMs[id] = now; // §15.8: the delta lists the new root because of this post
                    rt.readOffset = -1;
                    rt.mirror = MirrorState{};
                    rt.historyInFlight = false;
                    rt.historyDayKey = 0;
                    rt.cardSettledRecord.reset(); // a new thread's card is looked at by the next pass (§15.11)
                    rt.followCaughtUp = false; // and its transcript is read from the thread's own cursor
                }
            }
            if (!id.empty())
            {
                _log(L"[teams] thread made for " + sessionId.substr(0, 8) + L" (message " + id + L"); its history follows");
            }
            else
            {
                _noteProblem(L"a thread could not be made (" + (r.Ok() ? std::wstring{ L"the answer had no id" } : Describe(r)) + L")");
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_onRootPosted");
        }
    }

    TeamsService::CardStepResult TeamsService::_cardStep(const SessionInfo& s, const std::wstring& colorHex, int64_t nowMs, bool canEdit)
    {
        std::wstring rootId;
        std::wstring firstPrompt;
        std::wstring shownStateLine; // the state line the thread shows (Graph took it)
        std::wstring queuedStateLine; // the state line this run queued as a reply (no source can edit)
        uint64_t shownHash = 0;
        uint64_t shownFactsHash = 0;
        int64_t sinceStartMs = 0;
        bool adopted = false; // §15.11: the row was taken back from a card found in the channel — its hashes are not known
        bool adoptedClosed = false; // that card said "closed"
        CardStepFacts step;
        CardFace face;
        TeamsConfig config;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(s.id);
            if (it == _state.threads.end())
            {
                return CardStepResult::Settled; // no thread: no card
            }
            const Thread& t = it->second;
            rootId = t.rootId;
            firstPrompt = t.firstPrompt; // §9.1: the owner's words of a post that became the card stay on it
            shownHash = t.cardHash;
            shownFactsHash = t.cardFactsHash;
            shownStateLine = t.stateLine;
            adopted = t.adopted;
            adoptedClosed = t.adoptedClosed;
            // §15.10: what a restart lost (the model of the newest reply, the effort, the context size) is taken from the card
            // itself, so the first render after a start says what the card in the channel says.
            face.place = CardPlaceFactsForThread(s, t);
            ThreadRuntime& rt = _runtime[s.id];
            if (rt.contextSinceMs == 0 || rt.contextK != face.place.contextK)
            {
                rt.contextK = face.place.contextK;
                rt.contextSinceMs = nowMs; // the number moved, or this run sees it for the first time
            }
            queuedStateLine = rt.lastStateLine;
            step.editQueued = rt.cardEditQueued;
            step.closed = !s.live;
            step.contextK = face.place.contextK;
            step.shownContextK = t.cardContextK;
            step.contextSettled = !Msg::SessionTurnInFlight(s) && nowMs - rt.contextSinceMs >= Msg::kCardContextSettleMs;
            step.sinceLastEditMs = nowMs - t.lastCardEditMs;
            sinceStartMs = nowMs - _startedMs;
            config = _config;
            owner = _owner;
        }
        // The tick's clock was taken before this pass read the registry: a record written in between carries stamps a moment
        // AFTER it, and a "since" that lies ahead of the clock is left off the card (CardFactsFromSession). So the card is
        // built with a clock that is never behind its own session: it always says since when, and a card that settles
        // without its "since" — which no later pass would look at again (§15.11) — cannot happen.
        const int64_t cardNowMs = (std::max)(nowMs, Msg::CardStateSinceMs(s));
        CardFacts facts = CardFactsFromSession(s, colorHex, cardNowMs, firstPrompt);
        ApplyCardPlace(facts, face.place);
        facts.footer = CardFooterText(_install, s.id); // §15.11: the card's last line — the install and the session
        // §15.12: the session's note, which is no part of its record. ⚠ The settled key knows it by the shown notes'
        // generation (_notesGen): whatever changes a shown note moves that generation (_notesStep, _noteTeams).
        facts.note = _noteForCard(s.id);
        face.subject = CardSubject(s.state, colorHex, facts.title);
        const std::wstring html = BuildCardHtml(facts);
        face.hash = CardHash(face.subject, html);
        const std::wstring cardPath = MessagePath(config.teamId, config.channelId, rootId);
        if (face.hash == shownHash)
        {
            if (!step.editQueued)
            {
                return CardStepResult::Settled; // the card in the channel says exactly this: no call
            }
            // An edit waits for a card that is no longer wanted: the session went somewhere and came back to what the
            // channel shows. While it is still in the outbox it is taken out again — no call (its answer, which would
            // clear the mark, never comes: the mark is cleared here). One that the send thread took already is waited
            // for: its answer makes the step look again.
            std::lock_guard lk{ _mtx };
            const auto queuedEdit = std::find_if(_outbox.begin(), _outbox.end(), [&cardPath](const OutboxItem& queued) {
                return queued.op == GraphOp::Edit && queued.path == cardPath;
            });
            if (queuedEdit == _outbox.end())
            {
                return CardStepResult::Left;
            }
            _outbox.erase(queuedEdit);
            _runtime[s.id].cardEditQueued = false;
            return CardStepResult::Settled;
        }
        if (!canEdit)
        {
            // §4.2: no source can edit — the root stays as it was posted, and a state line the thread does not show yet is
            // told as a short reply. "Shows" is the row's (Thread::stateLine: what Graph took), so a start tells no line a
            // second time; the line this run queued is not queued again while its answer is on its way.
            if (face.subject != shownStateLine && face.subject != queuedStateLine)
            {
                {
                    std::lock_guard lk{ _mtx };
                    _runtime[s.id].lastStateLine = face.subject;
                }
                const std::wstring sid = s.id;
                const std::wstring line = face.subject;
                _postReply(s.id, L"<i>" + Msg::TgEscapeHtml(line) + L"</i>", AlertKind::None, OutboxPriority::Mirror, 0, [this, sid, line](const GraphResult& r) {
                    try
                    {
                        std::lock_guard lk{ _mtx };
                        if (r.Ok())
                        {
                            if (const auto it = _state.threads.find(sid); it != _state.threads.end())
                            {
                                it->second.stateLine = line; // Graph took the reply: the thread shows this line now
                                _stateDirty = true;
                            }
                        }
                        else if (const auto rt = _runtime.find(sid); rt != _runtime.end() && rt->second.lastStateLine == line)
                        {
                            rt->second.lastStateLine.clear(); // not told: a later pass that still wants this line posts it again
                            rt->second.cardSettledRecord.reset(); // and the card's step runs again although the session did not change
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the row keeps the older line, so this one is told once more at a later start.
                        LogSwallowedException(L"TeamsService::_cardStep (state line answer)");
                    }
                });
            }
            // Nothing more can be done for this card while no source edits: settled until the session, or the editor, changes.
            return CardStepResult::Settled;
        }
        // §15.10: the text differs — is the difference worth a call? A changed FACT is (once per card per 10 s); a context
        // size that only ticks, or the same facts drawn differently, is not, or goes one card at a time.
        face.factsHash = CardFactsHash(facts);
        step.factsChanged = face.factsHash != shownFactsHash;
        // §15.11: of a card that was taken back from the channel only two things are known — its state line and whether it
        // said "closed". Wrong in either: an edit now. Right in both: an open session's card is redrawn in the drawing lane
        // (after a lost store every card is such a card), a closed session's is final.
        const CardStepVerdict verdict = adopted ? AdoptedCardVerdict(step.editQueued, face.subject == shownStateLine, step.closed == adoptedClosed, step.closed,
                                                                     step.sinceLastEditMs) :
                                                  DecideCardStep(step);
        if (verdict == CardStepVerdict::Leave)
        {
            return CardStepResult::Left; // the card's next real change brings this difference along
        }
        if (verdict == CardStepVerdict::Wait)
        {
            return CardStepResult::Pending; // an edit is on its way, or the card's gap has not passed: the changes merge into the next edit
        }
        const bool drawingOnly = verdict == CardStepVerdict::Slow;
        OutboxItem item;
        item.priority = drawingOnly ? OutboxPriority::Drawing : OutboxPriority::Card;
        item.op = GraphOp::Edit;
        item.method = L"PATCH";
        item.path = cardPath;
        item.rootId = rootId;
        // ⚠ The subject goes with the body: a PATCH without it clears the root's subject (TEAMS.md §15.4).
        item.body = BuildPostJson(html, face.subject, AlertKind::None, owner);
        item.what = L"card edit " + s.id.substr(0, 8);
        const std::wstring sid = s.id;
        item.done = [this, sid, face, rootId](const GraphResult& r) { _onCardEdited(r, sid, face, rootId); };
        {
            std::lock_guard lk{ _mtx };
            if (drawingOnly)
            {
                // One card at a time across the channel, and not in a run's first minutes (SlowCardEditDue): a change that
                // comes to every card at once — a new day, a start after which every tab is parked — never fills the outbox.
                const bool slowEditWaits = std::any_of(_outbox.begin(), _outbox.end(), [](const OutboxItem& queued) { return queued.priority == OutboxPriority::Drawing; });
                const int64_t sinceLastSlowEditMs = _lastSlowCardEditMs > 0 ? nowMs - _lastSlowCardEditMs : INT64_MAX;
                if (!SlowCardEditDue(sinceStartMs, sinceLastSlowEditMs, slowEditWaits, step.sinceLastEditMs))
                {
                    return CardStepResult::Left; // not this card's turn: nothing more to do for it in this pass
                }
                _lastSlowCardEditMs = nowMs;
            }
            _runtime[s.id].cardEditQueued = true;
        }
        _enqueue(std::move(item));
        return CardStepResult::Pending;
    }

    void TeamsService::_onCardEdited(const GraphResult& r, const std::wstring& sessionId, const CardFace& face, const std::wstring& rootId) noexcept
    {
        try
        {
            bool gone = false;
            {
                std::lock_guard lk{ _mtx };
                ThreadRuntime& rt = _runtime[sessionId];
                rt.cardEditQueued = false;
                // §15.11: whatever the answer says, the card is looked at again at the next pass — it may show another
                // card than the session wants by now, or the edit failed and must be made again.
                rt.cardSettledRecord.reset();
                const auto it = _state.threads.find(sessionId);
                if (it != _state.threads.end() && it->second.rootId == rootId)
                {
                    it->second.lastCardEditMs = TeamsNowMs();
                    if (r.Ok())
                    {
                        // Graph took the edit: only now does the row say what the card shows (§15.10) — its text, its facts,
                        // its state line, and the place facts a later start takes from it.
                        RecordCardFace(it->second, face);
                        _stateDirty = true;
                    }
                    else if (r.httpStatus == 404)
                    {
                        // The owner deleted the thread: its record goes, and the next pass makes a new one (with the history).
                        _state.threads.erase(it);
                        _runtime.erase(sessionId);
                        _stateDirty = true;
                        gone = true;
                    }
                }
            }
            if (gone)
            {
                _log(L"[teams] the thread of " + sessionId.substr(0, 8) + L" is gone (deleted?): a new one is made");
            }
            else if (!r.Ok() && !r.aborted)
            {
                _noteProblem(L"a card could not be edited (" + Describe(r) + L")");
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_onCardEdited");
        }
    }

    void TeamsService::_approvalStep(const SessionInfo& s, int64_t nowMs)
    {
        bool planned = false;
        {
            std::lock_guard lk{ _mtx };
            ThreadRuntime& rt = _runtime[s.id];
            const bool entered = s.state == SessionState::NeedsApproval && (!rt.stateSeen || rt.lastState != SessionState::NeedsApproval);
            // A NeedsApproval restored at a start (it survives a restart, Rule #6) is no news: only a recent change rings.
            const bool fresh = s.stateChangedAtUnixMs > 0 && nowMs - s.stateChangedAtUnixMs < kAlertFreshMs;
            rt.lastState = s.state;
            rt.stateSeen = true;
            if (s.state != SessionState::NeedsApproval)
            {
                _approvalAlerts.erase(s.id); // answered at the PC before its notice went: there is nothing left to tell
            }
            // §15.12: a question dialog of this session that is shown in its thread IS this moment's "needs you" (its first
            // reply alerts): the notice would be a second alert for the same dialog.
            const bool dialogShown = std::any_of(_dialogs.begin(), _dialogs.end(), [&s](const QuestionDialog& d) {
                return d.sessionId == s.id && d.phase != QuestionDialog::Phase::Ended;
            });
            if (entered && fresh && !dialogShown && nowMs - rt.lastNeedsYouMs > kNeedsYouQuietMs && _approvalAlerts.count(s.id) == 0)
            {
                // The notice is planned, not posted: it goes with the screen's picture when the hosting window gives it
                // within kApprovalScreenWaitMs (_approvalAlertsStep), and a question that comes meanwhile takes its place.
                ApprovalAlert alert;
                alert.sinceMs = nowMs;
                _approvalAlerts[s.id] = std::move(alert);
                planned = true;
            }
        }
        if (!planned)
        {
            return;
        }
        const std::wstring sessionId = s.id;
        const int64_t sinceMs = nowMs;
        if (!_hooks.sessionAction)
        {
            _onApprovalScreen(sessionId, sinceMs, std::wstring{}); // a host without windows (the m5 harness): the notice goes alone
            return;
        }
        const std::weak_ptr<TeamsService> self = weak_from_this();
        // No window answered (none hosts the tab): the notice goes without a picture, at once.
        const auto once = std::make_shared<AnswerOnce>([self, sessionId, sinceMs]() {
            if (const auto me = self.lock())
            {
                me->_onApprovalScreen(sessionId, sinceMs, std::wstring{});
            }
        });
        try
        {
            // The STYLED snapshot (🖼️'s own): the window answers on its UI thread, and the picture is drawn on a worker.
            _hooks.sessionAction(sessionId, L"screen-snapshot", L"", [self, sessionId, sinceMs, once](std::wstring snapshot) {
                if (!once->Claim())
                {
                    return;
                }
                if (const auto me = self.lock())
                {
                    me->_onApprovalScreen(sessionId, sinceMs, std::move(snapshot));
                }
            });
        }
        catch (...)
        {
            // Rule #18. Recovery: the notice goes without a picture when its wait is over (_approvalAlertsStep).
            LogSwallowedException(L"TeamsService::_approvalStep (screen)");
        }
    }

    void TeamsService::_onApprovalScreen(const std::wstring& sessionId, int64_t sinceMs, std::wstring snapshot) noexcept
    {
        try
        {
            const std::weak_ptr<TeamsService> self = weak_from_this();
            // Puts the picture (or "none") into the plan it was asked for, and wakes the tick, which posts the notice.
            const auto finish = [self, sessionId, sinceMs](std::string png) {
                const auto me = self.lock();
                if (!me)
                {
                    return; // the service is gone (an app quit)
                }
                {
                    std::lock_guard lk{ me->_mtx };
                    const auto it = me->_approvalAlerts.find(sessionId);
                    if (it == me->_approvalAlerts.end() || it->second.sinceMs != sinceMs)
                    {
                        return; // the notice went without it meanwhile, was dropped, or this is an older plan's picture
                    }
                    it->second.png = std::move(png);
                    it->second.ready = true;
                }
                me->_wake();
            };
            if (snapshot.empty())
            {
                finish(std::string{});
                return;
            }
            // Drawn on a worker: Direct2D and WIC take tens of milliseconds for a full screen, and this runs on a window's
            // UI thread. The worker holds only a weak reference to the service.
            std::thread([finish, text = std::move(snapshot)]() noexcept {
                try
                {
                    std::string png;
                    if (const auto parsed = ParseScreenSnapshot(text))
                    {
                        ScreenImage image = RenderScreenSnapshotPng(*parsed);
                        png = std::move(image.png);
                    }
                    finish(std::move(png)); // "" = a snapshot this build cannot read, or a screen that could not be drawn
                }
                catch (...)
                {
                    // Rule #18: an exception escaping a std::thread would end the process. Recovery: no picture — the notice
                    // goes alone when its wait is over.
                    LogSwallowedException(L"TeamsService::_onApprovalScreen (worker)");
                }
            }).detach();
        }
        catch (...)
        {
            // Rule #18. Recovery (the worker could not start, or the plan could not be reached): the notice goes alone when
            // its wait is over.
            LogSwallowedException(L"TeamsService::_onApprovalScreen");
        }
    }

    void TeamsService::_approvalAlertsStep(int64_t nowMs)
    {
        // The plans whose picture is in, or whose wait is over, leave the list here; each is then judged with no lock held.
        std::vector<std::pair<std::wstring, ApprovalAlert>> due;
        {
            std::lock_guard lk{ _mtx };
            for (auto it = _approvalAlerts.begin(); it != _approvalAlerts.end();)
            {
                if (it->second.ready || nowMs - it->second.sinceMs >= kApprovalScreenWaitMs)
                {
                    due.emplace_back(it->first, std::move(it->second));
                    it = _approvalAlerts.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }
        for (const std::pair<std::wstring, ApprovalAlert>& entry : due)
        {
            // Plain references, not a structured binding: the lambda below names the session.
            const std::wstring& sessionId = entry.first;
            const ApprovalAlert& alert = entry.second;
            // Does the session still wait? The owner may have answered at the PC in the seconds the picture took: then
            // there is nothing to alert for.
            const auto s = _registry->GetWithoutQueue(sessionId);
            if (!s || !s->live || s->state != SessionState::NeedsApproval)
            {
                continue;
            }
            bool post = false;
            {
                std::lock_guard lk{ _mtx };
                ThreadRuntime& rt = _runtime[sessionId];
                // One alert per "needs you" (§6.4): a question or a plan that alerted since the plan, or a question dialog
                // that is shown now, is this moment's alert.
                const bool alertedSince = rt.lastNeedsYouMs >= alert.sinceMs;
                const bool dialogShown = std::any_of(_dialogs.begin(), _dialogs.end(), [&sessionId](const QuestionDialog& d) {
                    return d.sessionId == sessionId && d.phase != QuestionDialog::Phase::Ended;
                });
                if (!alertedSince && !dialogShown && _state.threads.count(sessionId) > 0)
                {
                    rt.lastNeedsYouMs = nowMs;
                    rt.lastApprovalAlertMs = nowMs;
                    post = true;
                }
            }
            if (!post)
            {
                continue;
            }
            if (!alert.png.empty() && alert.png.size() <= kImagePostMaxBytes)
            {
                _postImage(sessionId, ApprovalPostHtml(true), alert.png, AlertKind::NeedsYou, OutboxPriority::Alert);
            }
            else
            {
                // No picture came in time (no window, a screen that cannot be drawn, a picture too large for one post):
                // the notice alone, which points to the card's screen emoji.
                _postReply(sessionId, ApprovalPostHtml(false), AlertKind::NeedsYou, OutboxPriority::Alert, 0);
            }
        }
    }

    bool TeamsService::_mirrorStep(const SessionInfo& s, int64_t nowMs)
    {
        std::wstring path;
        bool historyDone = false;
        bool look = false;
        bool fromEnd = false; // §15.11: an adopted thread — its mirror takes the transcript up at its end
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(s.id);
            if (it == _state.threads.end())
            {
                return true; // no thread: nothing to mirror
            }
            path = it->second.transcriptPath;
            historyDone = it->second.historyDone;
            fromEnd = it->second.mirrorFromEnd;
            ThreadRuntime& rt = _runtime[s.id];
            if (path.empty() && nowMs - rt.lastResolveMs >= kResolveGapMs)
            {
                rt.lastResolveMs = nowMs;
                look = true;
            }
        }
        if (path.empty())
        {
            if (!look)
            {
                return false; // not looked for in this pass (it is looked for every 10 s): not known yet
            }
            // §15.11: the FAST lookup (ClaudeSpawn.h LookupClaudeTranscriptPath) — the transcript watch's index answers from
            // memory, both ways, so a session that has no transcript yet costs no walk over every project folder (311 folders
            // on the fleet of 2026-12-04). Its "none" can be a few milliseconds behind a transcript that was just created:
            // nothing lasting is decided from it here — the next look, 10 s later at most, finds the file, and the mirror
            // reads it from its start. With no index (a start, an outage) it walks the folders, as before.
            // A CLOSED session is the exception: "no transcript" finishes its thread for good (_threadsStep), and that is a
            // lasting decision — so its "none" is the folder walk's own verdict (ResolveClaudeTranscriptPath). The index is
            // asked first all the same: it knows the transcript of nearly every closed session, and the walk — hundreds of
            // file probes — is then made only for the few it does not know (§15.11: after a lost store every closed
            // session's thread comes back with no path in its row, and one pass looks them all up).
            path = LookupClaudeTranscriptPath(s.id);
            if (path.empty() && !s.live)
            {
                path = ResolveClaudeTranscriptPath(s.id);
            }
            if (path.empty())
            {
                if (fromEnd)
                {
                    // §15.11: no transcript exists, so there is no end to take it up at: whatever is written later is new,
                    // and is mirrored from its start.
                    std::lock_guard lk{ _mtx };
                    if (const auto it = _state.threads.find(s.id); it != _state.threads.end() && it->second.mirrorFromEnd)
                    {
                        it->second.mirrorFromEnd = false;
                        _stateDirty = true;
                    }
                }
                return true; // not prompted yet: nothing to mirror
            }
            std::lock_guard lk{ _mtx };
            if (const auto it = _state.threads.find(s.id); it != _state.threads.end())
            {
                it->second.transcriptPath = path;
                _stateDirty = true;
            }
        }
        if (fromEnd)
        {
            // §15.11: the thread was taken back from a card in the channel, and holds its history already. The cursor goes to
            // the transcript's end before anything is read — a read from the row's cursor (0) would post it all again.
            if (FileSizeOf(path) < 0)
            {
                return true; // the transcript is not there: nothing can be mirrored (the mark stays: a file that comes back is taken up at its end)
            }
            if (!_mirrorFromEnd(s.id, path))
            {
                return false; // the file changed under the read: the next pass sets the cursor
            }
        }
        if (!historyDone)
        {
            _historyStep(s.id, path);
            return false; // the replay goes on (or has just ended: the live step of a later pass says when all is read)
        }
        return _liveStep(s, path, nowMs);
    }

    void TeamsService::_historyStep(const std::wstring& sessionId, const std::wstring& path)
    {
        int64_t pos = 0;
        int64_t dayKey = 0;
        bool verbose = false;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                return;
            }
            const ThreadRuntime& rt = _runtime[sessionId];
            if (rt.historyInFlight)
            {
                return; // one window at a time: the next one starts where this one's answers commit
            }
            pos = it->second.transcriptOffset;
            dayKey = rt.historyDayKey;
            verbose = _config.verbose;
        }
        const int64_t size = FileSizeOf(path);
        if (size < 0)
        {
            return;
        }
        int64_t skipTo = -1;
        bool reachedEnd = true;
        const std::string bytes = pos < size ? ReadCompleteLines(path, pos, size, kHistoryWindowBytes, skipTo, reachedEnd) : std::string{};
        if (skipTo > 0)
        {
            // One line longer than the largest window: it cannot be shown, so the replay goes on after it.
            _commit(sessionId, skipTo);
            _log(L"[teams] the history of " + sessionId.substr(0, 8) + L" skips one line longer than 64 MB");
            return;
        }
        if (bytes.empty())
        {
            if (!reachedEnd)
            {
                return; // the file is changing under the read: the next pass reads again
            }
            // Nothing complete past the cursor: the history is everything before it, and the live mirror takes over here.
            {
                std::lock_guard lk{ _mtx };
                if (const auto it = _state.threads.find(sessionId); it != _state.threads.end())
                {
                    it->second.historyDone = true;
                    _stateDirty = true;
                }
                _runtime[sessionId].readOffset = -1;
            }
            _log(L"[teams] the history of " + sessionId.substr(0, 8) + L" is in its thread; the live mirror follows");
            return;
        }
        Msg::HistoryWindow w = Msg::SplitHistoryWindow(bytes, pos, reachedEnd);
        if (w.needMore || w.consumedTo < 0)
        {
            return;
        }
        if (reachedEnd)
        {
            // The replay's last window: the newest turn is left to the live mirror, which posts it as it goes on — and its
            // final reply, when the turn ended recently, alerts like any other.
            CutNewestTurn(w);
        }
        const std::vector<Msg::HistoryPlanPost> plan = Msg::PlanHistoryPosts(w, dayKey, {}, verbose, L"");
        std::vector<HistoryChunk> chunks = PackHistoryPosts(plan);
        // A commit-only last chunk joins the post before it: its commit must not overtake that post's answer.
        if (chunks.size() >= 2 && chunks.back().html.empty())
        {
            const int64_t commit = chunks.back().commitTo;
            chunks.pop_back();
            chunks.back().commitTo = (std::max)(chunks.back().commitTo, commit);
        }
        // The window's end is committed with its last post, even when no turn ends inside it.
        if (chunks.empty())
        {
            chunks.push_back(HistoryChunk{ std::wstring{}, w.consumedTo });
        }
        else
        {
            chunks.back().commitTo = (std::max)(chunks.back().commitTo, w.consumedTo);
        }
        {
            std::lock_guard lk{ _mtx };
            ThreadRuntime& rt = _runtime[sessionId];
            rt.historyDayKey = dayKey;
            rt.historyInFlight = true;
        }
        const bool finishes = reachedEnd;
        // The window's last answer frees the replay for its next window (or hands the thread to the live mirror).
        const std::function<void(const GraphResult&)> windowDone = [this, sessionId, finishes](const GraphResult&) {
            try
            {
                std::lock_guard lk{ _mtx };
                ThreadRuntime& rt = _runtime[sessionId];
                rt.historyInFlight = false;
                if (finishes)
                {
                    if (const auto it = _state.threads.find(sessionId); it != _state.threads.end())
                    {
                        it->second.historyDone = true;
                        _stateDirty = true;
                    }
                    rt.readOffset = -1;
                }
            }
            catch (...)
            {
                LogSwallowedException(L"TeamsService::_historyStep (window done)");
            }
        };
        for (size_t k = 0; k < chunks.size(); ++k)
        {
            const bool last = k + 1 == chunks.size();
            if (chunks[k].html.empty())
            {
                // Only possible as the window's single chunk (above): nothing to post, so its commit and its end happen now.
                _commit(sessionId, chunks[k].commitTo);
                if (last)
                {
                    windowDone(GraphResult{});
                }
                continue;
            }
            _postReply(sessionId, chunks[k].html, AlertKind::None, OutboxPriority::History, chunks[k].commitTo,
                       last ? windowDone : std::function<void(const GraphResult&)>{});
        }
    }

    bool TeamsService::_liveStep(const SessionInfo& s, const std::wstring& path, int64_t nowMs)
    {
        // §15.11: what the transcript watch counted for this session's transcript, taken BEFORE the read below: a change
        // that lands during the read moves the sequence again, so the next pass reads. With no watch (it starts, an
        // outage, a host without one) the stamp reads "not healthy", and every pass asks the file as before.
        const TranscriptWatchStamp watch = ProcessTranscriptStamp(s.id);
        int64_t from = 0;
        MirrorState st;
        bool verbose = false;
        bool questionsAnswered = false; // §15.12: a question registry is set — a question may be shown as a dialog's replies
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(s.id);
            if (it == _state.threads.end())
            {
                return true; // no thread: nothing to mirror
            }
            questionsAnswered = _asks != nullptr;
            ThreadRuntime& rt = _runtime[s.id];
            MirrorFollowFacts follow;
            follow.watchHealthy = watch.healthy;
            follow.caughtUp = rt.followCaughtUp;
            // A question that waits for its dialog's request is held like a text: the pass that follows settles it (its
            // time runs out, or a dialog takes it), with no change of the transcript to wake it.
            follow.holdsSomething = rt.mirror.holding || !rt.mirror.narrative.empty() || rt.mirror.questionHeld;
            follow.samePath = rt.followPath == path;
            follow.sameEpoch = rt.followSeenEpoch == watch.epoch;
            follow.sameTranscriptSeq = rt.followSeenTranscriptSeq == watch.transcriptSeq;
            follow.sinceLastLookMs = nowMs - rt.followLastStatMs;
            if (MirrorReadCanBeSkipped(follow))
            {
                // Nothing was written since the read that reached the file's end, and nothing is held: no stat, no read.
                // The mirror is at rest once every post it queued was answered.
                return it->second.transcriptOffset >= rt.commitWanted;
            }
            rt.followPath = path;
            rt.followSeenEpoch = watch.epoch;
            rt.followSeenTranscriptSeq = watch.transcriptSeq;
            rt.followLastStatMs = nowMs;
            rt.followCaughtUp = false; // until this pass's read reaches the end (every early way out below leaves it false)
            from = rt.readOffset >= 0 ? rt.readOffset : it->second.transcriptOffset;
            st = rt.mirror; // a copy: the send thread's answers touch the same runtime under the lock
            verbose = _config.verbose;
        }
        const int64_t size = FileSizeOf(path);
        if (size < 0)
        {
            return true; // the transcript is not there (deleted, or its drive is gone): nothing of it can be mirrored
        }
        if (size < from)
        {
            // The transcript shrank (rewritten by a tool): the mirror goes on from its new end, and nothing is posted twice.
            {
                std::lock_guard lk{ _mtx };
                if (const auto it = _state.threads.find(s.id); it != _state.threads.end())
                {
                    it->second.transcriptOffset = size;
                    _stateDirty = true;
                }
                ThreadRuntime& rt = _runtime[s.id];
                rt.readOffset = size;
                rt.mirror = MirrorState{};
            }
            _log(L"[teams] the transcript of " + s.id.substr(0, 8) + L" shrank: its mirror goes on from the new end");
            return false; // the next pass reads from the new end
        }
        std::vector<MirrorLine> lines;
        int64_t readTo = from;
        bool reachedEnd = true;
        if (from < size)
        {
            int64_t skipTo = -1;
            const std::string bytes = ReadCompleteLines(path, from, size, kLiveReadBytes, skipTo, reachedEnd);
            if (skipTo > 0)
            {
                std::lock_guard lk{ _mtx };
                _runtime[s.id].readOffset = skipTo; // one giant line: skipped (the committed cursor stays before it)
                return false; // the next pass reads what follows the line
            }
            size_t p = 0;
            while (p < bytes.size())
            {
                const size_t nl = bytes.find('\n', p);
                if (nl == std::string::npos)
                {
                    break;
                }
                MirrorLine line;
                line.at = from + static_cast<int64_t>(p);
                line.end = from + static_cast<int64_t>(nl) + 1;
                if (nl > p)
                {
                    auto parsed = ParseTranscriptJsonl(bytes.substr(p, nl - p));
                    if (!parsed.empty())
                    {
                        // Live mode: a fork's copies of its source's lines are history, never live news.
                        line.items = Msg::ClassifyTranscriptLine(parsed.front());
                    }
                }
                readTo = line.end;
                if (!line.items.empty())
                {
                    lines.push_back(std::move(line));
                }
                p = nl + 1;
            }
        }
        // A held text is the final reply once the session rests (or is closed) and every complete line was read.
        const bool resting = !s.live || (s.state != SessionState::Running && s.state != SessionState::NeedsApproval);
        const bool turnAtRest = resting && reachedEnd;
        std::vector<MirrorPost> posts;
        if (!lines.empty() || (turnAtRest && st.holding) || st.questionHeld)
        {
            // §7.5: a prompt the owner wrote in the thread is there already (their own reply): the mirror posts no "👤 You" for it.
            const std::wstring sid = s.id;
            const std::function<bool(const std::wstring&)> postedInTeams = [this, sid](const std::wstring& text) { return _consumeTeamsPrompt(sid, text); };
            // §15.12: the transcript's questions and their results meet the dialogs this connector shows. Only with a question
            // registry: without one nothing answers a question from Teams, and the mirror posts each as before M13.
            std::function<QuestionShow(const Msg::TopicItem&)> questionShown;
            std::function<std::wstring(const Msg::TopicItem&)> questionResult;
            if (questionsAnswered)
            {
                questionShown = [this, sid](const Msg::TopicItem& item) { return _questionForMirror(sid, item); };
                questionResult = [this, sid](const Msg::TopicItem& item) { return _questionResultForMirror(sid, item); };
            }
            posts = MirrorLines(st, lines, readTo, turnAtRest, verbose, nowMs - kAlertFreshMs, nowMs, {}, postedInTeams, questionShown, questionResult);
        }
        bool needsYou = false;
        int64_t commitWanted = 0; // the furthest commit this pass's posts ask for
        for (const MirrorPost& p : posts)
        {
            needsYou = needsYou || p.alert == AlertKind::NeedsYou;
            commitWanted = (std::max)(commitWanted, p.commitTo);
        }
        bool atRest = false;
        {
            std::lock_guard lk{ _mtx };
            ThreadRuntime& rt = _runtime[s.id];
            rt.readOffset = readTo;
            // Read before the move below: a held text or a narrative still waits for the turn's end, and a held question
            // for its dialog's request (§15.12).
            const bool holdsSomething = st.holding || !st.narrative.empty() || st.questionHeld;
            rt.mirror = std::move(st);
            if (needsYou)
            {
                rt.lastNeedsYouMs = nowMs; // the approval notice of the same moment stays quiet
            }
            rt.commitWanted = (std::max)(rt.commitWanted, commitWanted);
            // §15.11: caught up = every complete line was read and the file ends there (a torn last line, a capped read
            // and a file that grew meanwhile keep the next pass reading).
            rt.followCaughtUp = reachedEnd && readTo == size;
            // §15.10: at REST = every complete line was read, nothing was queued in this pass, nothing is held, and every
            // post the mirror queued in this run was answered (the committed cursor reached each one's commit). Only then
            // may a closed session's thread be finished: a post that still waits in the outbox would be lost with it.
            const auto it = _state.threads.find(s.id);
            const int64_t committed = it != _state.threads.end() ? it->second.transcriptOffset : 0;
            atRest = reachedEnd && posts.empty() && !holdsSomething && committed >= rt.commitWanted;
        }
        for (const MirrorPost& p : posts)
        {
            _postReply(s.id, p.html, p.alert, p.alert == AlertKind::None ? OutboxPriority::Mirror : OutboxPriority::Alert, p.commitTo);
        }
        return atRest;
    }

    void TeamsService::_postReply(const std::wstring& sessionId, const std::wstring& html, AlertKind alert, OutboxPriority priority, int64_t commitTo,
                                  std::function<void(const GraphResult&)> onDone)
    {
        TeamsConfig config;
        Owner owner;
        std::wstring rootId;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                return;
            }
            rootId = it->second.rootId;
            config = _config;
            owner = _owner;
            if (alert != AlertKind::None)
            {
                // D-C14: an alert is a trigger of the poll's pace — the owner is likely to answer soon, and likely here.
                const int64_t now = TeamsNowMs();
                _lastAlertMs = now;
                _threadActiveMs[rootId] = now;
            }
        }
        std::vector<std::wstring> parts;
        if (Utf8Length(html) > kTeamsPostMaxBytes)
        {
            parts = SplitTeamsHtml(html);
        }
        else
        {
            parts.push_back(html);
        }
        // §15.2: every part carries a sign. A reply that was split keeps ONE sign through its parts — the first part's own
        // (🤖 on Claude's reply, 👤 on a "You" line), Agentmaster's when the reply has none — so the second half of a long
        // answer of Claude's does not read as Agentmaster's words. Only the reply's first characters can be the sign.
        const std::wstring_view writtenSign = SignOf(PlainTextFromTeamsHtml(std::wstring_view{ html }.substr(0, 512)));
        const std::wstring_view sign = writtenSign.empty() ? kSignAgentmaster : writtenSign;
        for (size_t k = 0; k < parts.size(); ++k)
        {
            const bool last = k + 1 == parts.size();
            OutboxItem item;
            item.priority = priority;
            item.op = GraphOp::Post;
            item.method = L"POST";
            item.path = RepliesPath(config.teamId, config.channelId, rootId);
            // The alert rides the last part: the owner is called once the whole reply is there.
            item.body = BuildPostJson(parts[k], L"", last ? alert : AlertKind::None, owner, sign);
            item.what = L"reply in " + sessionId.substr(0, 8);
            item.lane = sessionId;
            item.rootId = rootId;
            const int64_t commit = last ? commitTo : 0;
            std::function<void(const GraphResult&)> after = last ? onDone : std::function<void(const GraphResult&)>{};
            // Known as Agentmaster's before its answer journals it: the poll may read the reply first (§7.2).
            _rememberOwnPost(rootId, parts[k], sign);
            item.done = [this, sessionId, rootId, commit, after](const GraphResult& r) {
                _journalPost(r, rootId);
                // A final answer moves the cursor — a write given up too, which would only fail again after a restart; a refusal
                // of the client's own (not a Graph address) does not.
                if (commit > 0 && !r.refused)
                {
                    _commit(sessionId, commit);
                }
                if (after)
                {
                    after(r);
                }
            };
            _enqueue(std::move(item));
        }
    }

    void TeamsService::_commit(const std::wstring& sessionId, int64_t commitTo) noexcept
    {
        try
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it != _state.threads.end() && commitTo > it->second.transcriptOffset)
            {
                it->second.transcriptOffset = commitTo;
                _stateDirty = true;
            }
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_commit");
        }
    }

    void TeamsService::_journalPost(const GraphResult& r, const std::wstring& rootId) noexcept
    {
        try
        {
            if (!r.Ok())
            {
                return;
            }
            const std::wstring id = r.body.StrAt(L"id");
            if (id.empty())
            {
                return;
            }
            const int64_t writtenMs = ParseGraphTimeMs(r.body.StrAt(L"createdDateTime")); // Graph's own time of the post (0 = not said)
            std::lock_guard lk{ _mtx };
            _noteOwnPostLocked(id, rootId, writtenMs);
        }
        catch (...)
        {
            // Rule #18. Recovery: this post is known as Agentmaster's by its sign alone (§15.2: the sign is the rule, the
            // id is the belt under it).
            LogSwallowedException(L"TeamsService::_journalPost");
        }
    }

    void TeamsService::_noteOwnPostLocked(const std::wstring& messageId, const std::wstring& rootId, int64_t writtenMs)
    {
        if (messageId.empty())
        {
            return;
        }
        if (!rootId.empty())
        {
            for (auto& entry : _state.threads)
            {
                Thread& thread = entry.second;
                if (thread.rootId != rootId)
                {
                    continue;
                }
                // A session's thread: the id goes into the thread's own row (§15.11) — unless a read met the reply already
                // (it is in the thread's memory then, and no read handles it again), or it lies under the thread's floor,
                // which no read reaches.
                const bool met = std::any_of(thread.seen.begin(), thread.seen.end(), [&messageId](const SeenReply& reply) { return reply.id == messageId; });
                const bool underFloor = writtenMs > 0 && writtenMs < thread.floorMs;
                if (!met && !underFloor)
                {
                    NoteOwnPost(thread.ownPosts, messageId, writtenMs);
                    _stateDirty = true;
                }
                return;
            }
        }
        // A root, or a reply in a thread that is no session's (the legend's, the Search thread, the owner's new post): this
        // run's list. Those places are read against a time mark of this run, so the list need not outlive it.
        NoteOwnPost(_runOwnPosts, messageId, writtenMs > 0 ? writtenMs : _graphNowMs(), kRunOwnPostsMax);
    }

    void TeamsService::_rememberOwnPost(const std::wstring& rootId, const std::wstring& html, std::wstring_view sign) noexcept
    {
        try
        {
            // Of the body as it is sent: the sender signs it (BuildPostJson), and a read gives the signed text back.
            const uint64_t fingerprint = PostFingerprint(PlainTextFromTeamsHtml(SignedPostHtml(html, sign)));
            if (fingerprint == 0)
            {
                return;
            }
            const int64_t now = TeamsNowMs();
            std::lock_guard lk{ _mtx };
            auto& list = _ownFingerprints[rootId];
            list.erase(std::remove_if(list.begin(), list.end(), [now](const auto& e) { return now - e.second > kOwnPostFingerprintMs; }), list.end());
            list.emplace_back(fingerprint, now);
        }
        catch (...)
        {
            // Rule #18. Recovery: this post is known only by its journal entry, once its answer comes.
            LogSwallowedException(L"TeamsService::_rememberOwnPost");
        }
    }

    bool TeamsService::_isRecentOwnPost(const std::wstring& rootId, const InboundMessage& m) noexcept
    {
        try
        {
            const uint64_t fingerprint = PostFingerprint(m.text);
            if (fingerprint == 0)
            {
                return false;
            }
            std::lock_guard lk{ _mtx };
            const auto it = _ownFingerprints.find(rootId);
            if (it == _ownFingerprints.end())
            {
                return false;
            }
            for (const auto& entry : it->second)
            {
                if (entry.first == fingerprint)
                {
                    // Agentmaster's own post, read before its answer journaled it: journaled now, never read as the owner's.
                    _noteOwnPostLocked(m.id, rootId, m.createdMs);
                    return true;
                }
            }
            return false;
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_isRecentOwnPost");
            return false;
        }
    }

    // ===== Graph's clock (§15.5) =============================================================================================

    void TeamsService::_noteServerClock(const GraphResult& r) noexcept
    {
        if (r.serverDateMs <= 0)
        {
            return; // no answer, or an answer without a readable Date: the difference known so far stays
        }
        // The Date header counts whole seconds and the answer took a moment to arrive, so the difference is right to about a
        // second: far finer than the rules that use it (10 minutes, a day).
        _graphClockOffsetMs.store(r.serverDateMs - TeamsNowMs());
    }

    int64_t TeamsService::_graphNowMs() const noexcept
    {
        return TeamsNowMs() + _graphClockOffsetMs.load();
    }

    // ===== one install per channel (§15.3) ===================================================================================

    bool TeamsService::_leaseStep(json::Value* firstPage)
    {
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        std::wstring legendId;
        std::wstring ownerId;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            legendId = _state.legendId;
            ownerId = _owner.id;
        }
        if (!http || legendId.empty())
        {
            return false;
        }
        // The legend's replies, newest first, until a lease is found: the NEWEST lease names the install that holds the channel.
        std::optional<LeaseInfo> newest;
        std::wstring link = RepliesPath(config.teamId, config.channelId, legendId) + L"?$top=" + std::to_wstring(kRepliesPerRead);
        for (int pageNumber = 1; pageNumber <= kMaxReplyPagesPerRead; ++pageNumber)
        {
            GraphResult r;
            if (!_readGet(*http, link, L"legend replies", r))
            {
                return false; // no source can read now: asked again at the next poll
            }
            if (!r.Ok())
            {
                if (r.httpStatus == 404)
                {
                    // The legend is gone (the owner deleted it), and its leases with it. The state forgets it.
                    std::lock_guard lk{ _mtx };
                    if (_state.legendId == legendId)
                    {
                        _state.legendId.clear();
                        _state.legendCreatedMs = 0;
                        _state.legendReactions.clear();
                        _stateDirty = true;
                        _legendEditQueued = false; // an edit of the gone post that is on its way answers for no legend (_onLegendEdited)
                        if (_hold == Hold::Silent)
                        {
                            // It was the HOLDER's legend. The holder posts a new one in its place; this install looks for it
                            // in what the channel changed since (the start's search again) before it would post one itself.
                            _hold = Hold::Checking;
                            _leaseDecided = false;
                            _holder = LeaseInfo{};
                            _channelSearched = false;
                            _legendCandidateId.clear();
                            _legendCandidateMs = 0;
                            _pollNow = true;
                        }
                        else
                        {
                            // This install's own: the tick posts a new one, and its lease under it (_onLegendPosted).
                            _channelSearched = true;
                        }
                    }
                }
                return false;
            }
            if (firstPage && pageNumber == 1)
            {
                *firstPage = r.body; // §15.12: the legend's newest replies, for the owner's commands under it (_legendCommands)
            }
            std::vector<LeaseInfo> leases = LeasesInPage(r.body, ownerId);
            if (!leases.empty())
            {
                newest = std::move(leases.front());
                break;
            }
            link = r.body.StrAt(L"@odata.nextLink");
            if (link.empty())
            {
                break;
            }
        }
        const LeaseVerdict verdict = DecideLease(newest, _install.id);
        if (verdict == LeaseVerdict::Other)
        {
            _goSilent(*newest);
            return false;
        }
        bool began = false;
        {
            std::lock_guard lk{ _mtx };
            began = !_leaseDecided || _hold != Hold::Working;
            _leaseDecided = true;
            _holder = LeaseInfo{};
            if (_hold == Hold::Silent)
            {
                // The lease that silenced this install is gone (a silent install looks every few minutes, _pollOnce). What a
                // straggling step left marked as in flight while it was silent is forgotten, as a start forgets it.
                _runtime.clear();
                _legendPosting = false;
                _legendEditQueued = false;
                _searchPosting = false;
            }
            if (_hold == Hold::Checking || _hold == Hold::Silent)
            {
                _hold = Hold::Working;
            }
        }
        if (verdict == LeaseVerdict::Free)
        {
            // Nobody holds the channel: this install takes it. Two installs that both find it free both post a lease; each
            // then reads the legend's thread again (the other's lease changed it), and the newest lease decides for both.
            // After the hold changed: a silent install's own writes are dropped when they are queued (_enqueue).
            _postLease();
        }
        if (began)
        {
            _log(L"[teams] this install holds the channel (" + _install.label + L", " + _install.id + L")");
        }
        return true;
    }

    void TeamsService::_postLease(bool ownersWord)
    {
        std::wstring legendId;
        {
            std::lock_guard lk{ _mtx };
            if (_leasePosting || _state.legendId.empty())
            {
                return; // one lease post at a time; and a lease hangs under a legend
            }
            if (!ownersWord && (_hold == Hold::Silent || _hold == Hold::NotPrivate))
            {
                // The hold changed since the caller looked: an install that is silent takes the channel only by the owner's
                // word. Checked under the lock that sets the mark below, so a write the queue would drop never leaves the
                // mark set (its answer, which clears the mark, would never come).
                return;
            }
            _leasePosting = true;
            legendId = _state.legendId;
        }
        _postToRoot(
            legendId,
            LeaseHtml(_install, DateClockWord(TeamsNowMs())),
            [this, legendId](const GraphResult& r) {
                try
                {
                    bool took = false;
                    bool stale = false;
                    {
                        std::lock_guard lk{ _mtx };
                        _leasePosting = false;
                        if (r.Ok())
                        {
                            if (_state.legendId != legendId)
                            {
                                // It hangs under a post that is no longer the legend (a second legend was folded while this
                                // lease was on its way): it names nobody. The legend's own leases decide.
                                stale = true;
                            }
                            else
                            {
                                // The lease is in the channel, and it is the newest one: this install holds the channel. A
                                // Take over ends the silence here; what a straggling step left marked as in flight while the
                                // install was silent is forgotten, as a start forgets it.
                                took = _hold == Hold::Silent || _hold == Hold::Checking;
                                _leaseDecided = true;
                                _holder = LeaseInfo{};
                                if (took)
                                {
                                    _hold = Hold::Working;
                                    _runtime.clear();
                                    _legendPosting = false;
                                    _legendEditQueued = false;
                                    _searchPosting = false;
                                }
                                _pollNow = true;
                            }
                        }
                    }
                    _cv.notify_all();
                    if (!r.Ok() && !r.aborted)
                    {
                        _noteProblem(L"the lease could not be posted (" + Describe(r) + L")");
                    }
                    else if (stale)
                    {
                        _log(L"[teams] a lease was posted under a post that is no longer the legend (message " + legendId + L"): it decides nothing");
                    }
                    else if (took)
                    {
                        _log(L"[teams] this install took the channel (" + _install.label + L", " + _install.id + L")");
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the lease may be posted while this install still counts itself silent; the next
                    // look at the legend's thread (a silent install looks every few minutes) reads the lease, and it works.
                    LogSwallowedException(L"TeamsService::_postLease (answer)");
                }
            },
            AlertKind::None,
            ownersWord);
    }

    void TeamsService::_goSilent(const LeaseInfo& holder) noexcept
    {
        try
        {
            size_t dropped = 0;
            bool wasSilent = false;
            {
                std::lock_guard lk{ _mtx };
                wasSilent = _hold == Hold::Silent;
                _hold = Hold::Silent;
                _holder = holder;
                _leaseDecided = true;
                _silentCheckedMs = TeamsNowMs(); // the lease was read just now: looked at again in a few minutes (_pollOnce)
                // Nothing more goes out: the queued writes are dropped (their answers never come), and what the run had in
                // flight is forgotten, as a start forgets it. The writes that settle the hold stay (OutboxItem::evenSilent):
                // the owner's own Take over, and the edit that folds this install's second legend.
                const size_t before = _outbox.size();
                _outbox.erase(std::remove_if(_outbox.begin(), _outbox.end(), [](const OutboxItem& item) { return !item.evenSilent; }), _outbox.end());
                dropped = before - _outbox.size();
                _heldRoots.clear();
                _checkingLink.clear(); // with the roots it was past: an install that works here again reads from the state's link
                _pendingReads.clear(); // a silent install reads no thread
                _runtime.clear();
                _tracks.clear();
                _legendPosting = false;
                _legendEditQueued = false;
                _searchPosting = false;
                // A lease this install queued by itself went with the queue; the owner's one (a Take over) is still in it,
                // and a second click then posts one more of the same install's, which changes nothing.
                _leasePosting = false;
            }
            if (!wasSilent)
            {
                _log(L"[teams] silent: " + (holder.label.empty() ? std::wstring{ L"another install" } : holder.label) + L" (" + holder.id + L") holds this channel" +
                     (dropped > 0 ? L"; " + std::to_wstring(dropped) + L" queued calls dropped" : std::wstring{}) + L". Take over in Settings moves the channel here");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the hold may not have changed; the next read of the legend's thread decides again.
            LogSwallowedException(L"TeamsService::_goSilent");
        }
    }

    void TeamsService::_notWorkingRoot(const InboundMessage& root)
    {
        std::lock_guard lk{ _mtx };
        if (_hold != Hold::Checking)
        {
            return; // silent, or refused by the channel's kind: nothing of the channel is kept
        }
        if (_state.legendId.empty() && IsLegendRoot(root, _owner.id))
        {
            // A legend that is in the channel already — another install's, or this install's own from before its state was
            // lost. The OLDEST one is the legend: it is adopted when the whole channel was read (_pollOnce).
            if (_legendCandidateId.empty() || (root.createdMs > 0 && root.createdMs < _legendCandidateMs))
            {
                _legendCandidateId = root.id;
                _legendCandidateMs = root.createdMs;
            }
            return;
        }
        if (root.id == _state.legendId)
        {
            // The legend itself: its leases are read by _leaseStep. Its own time is kept when the state has none (a state
            // from before the leases): of two legends the older one is the legend (_legendRival).
            if (_state.legendCreatedMs == 0 && root.createdMs > 0)
            {
                _state.legendCreatedMs = root.createdMs;
                _stateDirty = true;
            }
            return;
        }
        // Kept until the lease says whether this install may act on it. A root the delta lists twice is kept once, as it
        // was last given.
        for (InboundMessage& kept : _heldRoots)
        {
            if (kept.id == root.id)
            {
                kept = root;
                return;
            }
        }
        _heldRoots.push_back(root);
    }

    void TeamsService::_legendRival(const InboundMessage& root)
    {
        std::wstring mine;
        int64_t mineMs = 0;
        bool posting = false;
        TeamsConfig config;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            mine = _state.legendId;
            mineMs = _state.legendCreatedMs;
            posting = _legendPosting;
            config = _config;
            owner = _owner;
        }
        if (root.id == mine)
        {
            return;
        }
        if (mine.empty())
        {
            // This install works with no legend of its own yet (a mirror that began to read before it posted one): the
            // legend that is in the channel is the legend. Not while its own post is on its way: that one then becomes a
            // second legend, and the older one's next change (its board is edited whenever the fleet moves) comes here again.
            if (posting)
            {
                return;
            }
            {
                std::lock_guard lk{ _mtx };
                if (!_state.legendId.empty())
                {
                    return; // one came meanwhile
                }
                _state.legendId = root.id;
                _state.legendCreatedMs = root.createdMs;
                _state.legendReactions = root.reactions;
                _stateDirty = true;
                _leaseDecided = false;
                _legendEditQueued = false;
                _legendBoardHash = 0; // the adopted legend's board is not this install's: its first edit writes it
            }
            _log(L"[teams] a legend is in the channel already (message " + root.id + L"): it is adopted, and no second one is posted");
            _leaseStep();
            return;
        }
        // Of two legends the OLDER one is the legend; two posts of one millisecond are told apart by their ids, so both
        // installs name the same one.
        const bool otherIsOlder = root.createdMs < mineMs || (root.createdMs == mineMs && root.id < mine);
        if (root.createdMs <= 0 || mineMs <= 0 || !otherIsOlder)
        {
            return; // the other legend is the younger one (or an age is not known): its install folds it, this one does nothing
        }
        // The other legend is the legend. This install's own is edited down to a dot (subject and body: a PATCH without a
        // subject clears it), and the older legend's leases decide who works.
        OutboxItem item;
        item.priority = OutboxPriority::Legend;
        item.op = GraphOp::Edit;
        item.method = L"PATCH";
        item.path = MessagePath(config.teamId, config.channelId, mine);
        item.rootId = mine;
        item.body = BuildPostJson(L"\x00B7", L"\x00B7", AlertKind::None, owner);
        item.what = L"second legend folded";
        item.evenSilent = true; // it must go out also when the older legend's lease makes this install silent
        {
            // A board edit of the folded post that still waits would write the legend's subject back after the fold, and
            // the post would be a second legend again: it leaves the queue before the fold goes in.
            std::lock_guard lk{ _mtx };
            const std::wstring& foldedPath = item.path;
            _outbox.erase(std::remove_if(_outbox.begin(), _outbox.end(), [&foldedPath](const OutboxItem& queued) { return queued.op == GraphOp::Edit && queued.path == foldedPath; }),
                          _outbox.end());
        }
        _enqueue(std::move(item));
        {
            std::lock_guard lk{ _mtx };
            _state.legendId = root.id;
            _state.legendCreatedMs = root.createdMs;
            _state.legendReactions = root.reactions;
            _stateDirty = true;
            _leaseDecided = false;
            _leasePosting = false; // a lease on its way hangs under the folded post: it decides nothing (_postLease's answer)
            _legendEditQueued = false; // so does an edit of the folded post's board
            _legendBoardHash = 0; // the adopted legend's board is not this install's: its first edit writes it
        }
        _log(L"[teams] two legends in the channel: the older one (message " + root.id + L") is the legend; this install's own (message " + mine + L") is folded");
        _leaseStep();
    }

    void TeamsService::_capabilityStep(int64_t nowMs)
    {
        CapabilityNotice readNotice = CapabilityNotice::None;
        CapabilityNotice editNotice = CapabilityNotice::None;
        std::wstring legendId;
        {
            std::lock_guard lk{ _mtx };
            const bool canRead = !_readsBy.empty();
            const bool canEdit = !_editsBy.empty();
            // That it worked in this channel at some time is kept: only then is "it cannot" a LOSS (a first start that waits
            // for its sign-in lost nothing, and the cog shows its code).
            if (canRead && !_state.couldRead)
            {
                _state.couldRead = true;
                _stateDirty = true;
            }
            if (canEdit && !_state.couldEdit)
            {
                _state.couldEdit = true;
                _stateDirty = true;
            }
            _readLostSinceMs = canRead ? 0 : (_readLostSinceMs > 0 ? _readLostSinceMs : nowMs);
            _editLostSinceMs = canEdit ? 0 : (_editLostSinceMs > 0 ? _editLostSinceMs : nowMs);
            legendId = _state.legendId;
            if (legendId.empty() || _postsBy.empty())
            {
                return; // nowhere to say it, or nothing can post: the status line says it
            }
            // Reading is expected only with an app and with inbound switched on; editing only with the Azure CLI switched on.
            if (!_config.clientId.empty() && _config.inbound != InboundMode::None)
            {
                readNotice = DecideCapabilityNotice(canRead, _state.couldRead, _state.toldReadLost, _readLostSinceMs, nowMs);
            }
            if (_config.useAzureCli)
            {
                editNotice = DecideCapabilityNotice(canEdit, _state.couldEdit, _state.toldEditLost, _editLostSinceMs, nowMs);
            }
            // Marked when the notice is queued: each loss is told once, and each end once.
            if (readNotice != CapabilityNotice::None)
            {
                _state.toldReadLost = readNotice == CapabilityNotice::Lost;
                _stateDirty = true;
            }
            if (editNotice != CapabilityNotice::None)
            {
                _state.toldEditLost = editNotice == CapabilityNotice::Lost;
                _stateDirty = true;
            }
        }
        if (readNotice == CapabilityNotice::Lost)
        {
            // With an @mention: the owner must hear that the channel went deaf (their replies do nothing now).
            _postToRoot(legendId, ReadLostNoticeHtml(), {}, AlertKind::Error);
            _log(L"[teams] nothing can read the channel any more: told under the legend");
        }
        else if (readNotice == CapabilityNotice::Back)
        {
            _postToRoot(legendId, ReadBackNoticeHtml(), {});
            _log(L"[teams] the channel is read again: told under the legend");
        }
        if (editNotice == CapabilityNotice::Lost)
        {
            _postToRoot(legendId, EditLostNoticeHtml(), {});
            _log(L"[teams] nothing can edit a post any more: told under the legend");
        }
        else if (editNotice == CapabilityNotice::Back)
        {
            _postToRoot(legendId, EditBackNoticeHtml(), {});
            _log(L"[teams] posts are edited again: told under the legend");
        }
    }

    void TeamsService::_pcNoticeStep(int64_t nowMs) noexcept
    {
        try
        {
            std::function<void(const std::wstring&, const std::wstring&)> notifier;
            {
                std::lock_guard lk{ _mtx };
                if (!_readsBy.empty())
                {
                    // A source reads: a loss that was told has ended (the owner signed in again). Nothing is shown for the
                    // end — it is the owner's own act at this PC —, and the mark goes, so the next loss is told again.
                    if (_state.toldReadLostAtPc)
                    {
                        _state.toldReadLostAtPc = false;
                        _stateDirty = true;
                    }
                    return;
                }
                // Reading is expected only with an app and with inbound switched on (the channel's notice asks the same,
                // _capabilityStep). With no notifier, or with the app's notifications off, there is no way to say it now:
                // nothing is marked, so the loss is told when a way comes.
                const bool readExpected = !_config.clientId.empty() && _config.inbound != InboundMode::None;
                if (!readExpected || !_pcNotifier || !_pcNotifications)
                {
                    return;
                }
                // The same rule as the channel's notice: only a capability that WORKED here is lost, only after the grace
                // (a token's renewal looks the same for a moment), and once.
                if (DecideCapabilityNotice(false, _state.couldRead, _state.toldReadLostAtPc, _readLostSinceMs, nowMs) != CapabilityNotice::Lost)
                {
                    return;
                }
                notifier = _pcNotifier; // the copy first: it can throw, and a mark without a notification would hide the loss
                _state.toldReadLostAtPc = true; // marked when it is handed over: once per loss
                _stateDirty = true;
            }
            // Outside the lock: the notifier is the app layer's (a Windows notification), and may take its time.
            notifier(ReadLostPcTitle(), ReadLostPcText());
            _log(L"[teams] nothing can read the channel any more: told at the PC (a notification)");
        }
        catch (...)
        {
            // Rule #18. Recovery: the notification may not have shown; the mark stands (a notifier that throws would throw
            // at every tick), and the channel's notice and the status line still say it.
            LogSwallowedException(L"TeamsService::_pcNoticeStep");
        }
    }

    // ===== inbound: the poll (§7) ============================================================================================

    void TeamsService::_pollLoop() noexcept
    {
        int64_t nextAt = 0;
        // The poll before this wait read the channel. Only then is the next poll pulled forward (a session's state change,
        // reads that wait): when the channel could not be read (no reader, a failure, a throttle), reading sooner helps
        // nothing, and the failure's own delay — a 429's Retry-After among them — stands.
        bool lastPollRead = true;
        for (;;)
        {
            try
            {
                {
                    std::unique_lock lk{ _mtx };
                    // Waits for the next poll's time, for the tick's state load at a start, or for the stop. A poll that is asked
                    // for NOW (_pollNow: the start's checks are done, the channel was taken over) ends the wait at once. The
                    // pace's time (nextAt) is pulled forward — never pushed back — by a session's state change (_pollSoon), by
                    // reads that did not fit into the poll before, and by a thread's second read that is due (§15.7, §15.8).
                    for (;;)
                    {
                        if (_stopping)
                        {
                            return;
                        }
                        if (!_stateLoaded)
                        {
                            _cv.wait_for(lk, std::chrono::milliseconds(200));
                            continue;
                        }
                        const int64_t now = TeamsNowMs();
                        bool readsWait = false; // a read that is due waits: it did not fit, or it failed and is tried again
                        int64_t secondReadDueMs = 0; // the earliest read that is not due yet
                        for (const PendingRead& read : _pendingReads)
                        {
                            if (read.notBeforeMs <= now)
                            {
                                readsWait = true;
                            }
                            else if (secondReadDueMs == 0 || read.notBeforeMs < secondReadDueMs)
                            {
                                secondReadDueMs = read.notBeforeMs;
                            }
                        }
                        const int64_t at = NextPollAtMs(nextAt, (_pollSoon || readsWait) && lastPollRead, _lastPollEndMs, lastPollRead ? secondReadDueMs : 0);
                        if (_pollNow || now >= at)
                        {
                            break;
                        }
                        const int64_t wait = (std::min)(int64_t{ 1000 }, at - now);
                        _cv.wait_for(lk, std::chrono::milliseconds(wait > 0 ? wait : 1));
                    }
                    _pollNow = false;
                    _pollSoon = false;
                }
                int retryAfterSec = 0;
                const PollOutcome outcome = _pollOnce(retryAfterSec);
                lastPollRead = outcome == PollOutcome::Changed || outcome == PollOutcome::Unchanged;
                PollFacts facts;
                {
                    std::lock_guard lk{ _mtx };
                    facts.nowMs = TeamsNowMs();
                    // D-C14: the pace counts from the last trigger — the start, the owner's last action, the last alert.
                    facts.lastTriggerMs = (std::max)({ _startedMs, _lastOwnerActionMs, _lastAlertMs });
                    _lastPollEndMs = facts.nowMs;
                }
                int64_t delay = NextPollDelayMs(facts);
                if (outcome == PollOutcome::NotReady)
                {
                    delay = kPollNotReadyMs; // the channel's kind is not decided yet (the tick asks): looked at again soon
                }
                else if (outcome == PollOutcome::NoReader)
                {
                    delay = 30'000; // nothing here reads (no token for it, a silent install, inbound off): looked at again in 30 s
                }
                else if (retryAfterSec > 0)
                {
                    delay = (std::max)(delay * 2, static_cast<int64_t>(retryAfterSec) * 1000); // §7.3: a 429 doubles the next delay once
                }
                else if (outcome == PollOutcome::Failed)
                {
                    delay = (std::max)(delay, int64_t{ 30'000 });
                }
                nextAt = TeamsNowMs() + delay;
            }
            catch (...)
            {
                // Rule #18; recovery: this poll is lost, the next one comes in 30 s.
                LogSwallowedException(L"TeamsService::_pollLoop");
                nextAt = TeamsNowMs() + 30'000;
                lastPollRead = false;
            }
        }
    }

    bool TeamsService::_readGet(GraphClient& http, const std::wstring& pathOrUrl, std::wstring_view what, GraphResult& result, uint32_t timeoutMs)
    {
        bool useCli = false;
        int64_t waitMs = 0;
        {
            std::lock_guard lk{ _mtx };
            useCli = _config.useAzureCli;
            // This read's slot: a gap after the read before it. The slot is TAKEN here, under the lock, so a read that
            // another thread asks for at the same moment (the send thread's look for a post whose answer was lost, §15.10,
            // beside the poll's reads) goes one gap later and the two never read inside one gap.
            const int64_t now = TeamsNowMs();
            const int64_t at = (std::max)(now, _lastReadMs + _readGapMs);
            waitMs = at - now;
            _lastReadMs = at;
        }
        if (waitMs > 0)
        {
            // Graph allows one read a second per channel: reads keep their gap (a stop ends the wait).
            std::unique_lock lk{ _mtx };
            _cv.wait_for(lk, std::chrono::milliseconds(waitMs), [this] { return _stopping; });
            if (_stopping)
            {
                result = GraphResult{};
                result.transportFailed = true;
                result.aborted = true;
                return true;
            }
        }
        const SourceTokens tokens = _sourceTokens(http, useCli);
        const std::optional<size_t> source = PickTokenFor(GraphOp::Read, tokens.views, _refusedNow(TeamsNowMs()));
        if (!source)
        {
            return false;
        }
        const AccessToken& token = *source == kAppSource ? *tokens.app : *tokens.cli;
        result = http.Call(L"GET", pathOrUrl, token.token, nullptr, what, timeoutMs);
        _noteServerClock(result); // §15.5: every answer of Graph's tells its clock
        {
            std::lock_guard lk{ _mtx };
            // The gap counts from this read's END too (a slow read must not be followed at once) — never back before a slot
            // that another thread took meanwhile.
            _lastReadMs = (std::max)(_lastReadMs, TeamsNowMs());
            if (result.httpStatus == 403)
            {
                _refused.emplace_back(RefusedPair{ *source, GraphOp::Read }, TeamsNowMs() + kRefusedForMs);
            }
        }
        if (result.httpStatus == 401)
        {
            // The token was refused: that source renews it before the next read.
            if (*source == kAppSource)
            {
                _app.Forget();
            }
            else
            {
                _cli->Forget();
            }
        }
        return true;
    }

    TeamsService::PollOutcome TeamsService::_pollOnce(int& retryAfterSec)
    {
        retryAfterSec = 0;
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        std::wstring link;
        bool leaseDue = false;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            if (!_kindDecided)
            {
                return PollOutcome::NotReady; // §15.4: the channel's kind is asked first (the tick); nothing is read before it
            }
            if (_hold == Hold::NotPrivate || _config.inbound == InboundMode::None)
            {
                return PollOutcome::NoReader; // §15.4, §15.6: this install reads nothing of the channel
            }
            if (_hold == Hold::Silent)
            {
                // §15.3: a silent install reads nothing of the channel but, every few minutes, who holds it. So it works again
                // by itself when the lease that silenced it is gone (the owner deleted that reply in Teams: the lease before
                // it holds again), and two installs that silenced each other in one moment do not both stay silent.
                const int64_t now = TeamsNowMs();
                if (_state.legendId.empty() || now - _silentCheckedMs < kSilentRecheckMs)
                {
                    return PollOutcome::NoReader;
                }
                _silentCheckedMs = now;
                leaseDue = true;
            }
            else
            {
                leaseDue = !_leaseDecided && !_state.legendId.empty();
            }
        }
        if (!http)
        {
            return PollOutcome::NoReader;
        }
        if (leaseDue && !_leaseStep())
        {
            // §15.3: who holds the channel is asked before anything in it is acted on. Silent (still, or now), or the legend's
            // thread could not be read: nothing more is read in this poll.
            std::lock_guard lk{ _mtx };
            return _hold == Hold::Silent ? PollOutcome::NoReader : PollOutcome::Failed;
        }
        // The roots that were kept while the start's checks ran (_notWorkingRoot): this install works now, so they are
        // handled, in the order the channel gave them.
        std::vector<InboundMessage> kept;
        {
            std::lock_guard lk{ _mtx };
            if (_hold == Hold::Working)
            {
                kept.swap(_heldRoots);
            }
            // Read here: _leaseStep may have changed the state (a legend that is gone). While the start's checks ran, the
            // read went on from a link that is kept in memory only (below): the state's link is still the older one.
            link = _checkingLink.empty() ? _state.deltaLink : _checkingLink;
            if (link.empty())
            {
                _fullSync = true; // the channel is read from its start: what it lists reports no change (§15.8)
                if (_state.threads.empty() && !_state.adopting)
                {
                    // §15.11: the whole channel is about to be read, and the store knows no thread — a first start, or a
                    // store that was lost. Every card of this install's that the read lists is a thread to take back
                    // (_noteCard), and no new thread is posted until the read is done (_threadsStep, kAdoptHoldMaxMs).
                    _state.adopting = true;
                    _stateDirty = true;
                }
            }
            // §15.8: a write of Agentmaster's own that ended after the poll BEFORE this one explains why this one lists its
            // thread. The two times are kept here, where the delta is about to be read.
            _prevPollStartMs = _pollStartMs;
            _pollStartMs = TeamsNowMs();
        }
        for (const InboundMessage& root : kept)
        {
            try
            {
                _noteChangedRoot(root, true); // kept from a first sync: a listing of the whole channel
            }
            catch (...)
            {
                // Rule #18; recovery: this root is skipped; its thread is read again when it changes next.
                LogSwallowedException(L"TeamsService::_pollOnce (a kept root)");
            }
        }
        if (link.empty())
        {
            link = ChannelMessagesPath(config.teamId, config.channelId) + L"/delta"; // the first sync, from the channel's start
        }
        const PollOutcome outcome = _readDeltaPages(*http, std::move(link), !kept.empty(), retryAfterSec);
        if (outcome == PollOutcome::Changed || outcome == PollOutcome::Unchanged)
        {
            // §15.7: the delta was one request; now at most kThreadReadsPerPoll of the reads that wait. Not after a delta
            // that could not be read: the thread reads would fail the same way, and they keep their place.
            _runThreadReads();
        }
        return outcome;
    }

    TeamsService::PollOutcome TeamsService::_readDeltaPages(GraphClient& http, std::wstring link, bool changed, int& retryAfterSec)
    {
        for (int page = 0; page < kMaxDeltaPagesPerPoll; ++page)
        {
            GraphResult r;
            if (!_readGet(http, link, L"channel poll", r))
            {
                return PollOutcome::NoReader;
            }
            if (r.aborted)
            {
                return PollOutcome::Failed;
            }
            if (!r.Ok())
            {
                if (r.httpStatus == 429)
                {
                    retryAfterSec = r.retryAfterSec > 0 ? r.retryAfterSec : 5;
                    return PollOutcome::Failed;
                }
                if (r.httpStatus == 400 || r.httpStatus == 404 || r.httpStatus == 410)
                {
                    // A link that is no longer good (an expired delta token, a reset sync): the next poll syncs from the
                    // channel's start. Its posts are no new requests: each is judged by its age and by the state's list of
                    // the posts already handled (_onChangedRoot, §15.9).
                    {
                        std::lock_guard lk{ _mtx };
                        _checkingLink.clear();
                        if (!_state.deltaLink.empty())
                        {
                            _state.deltaLink.clear();
                            _stateDirty = true;
                        }
                    }
                    _log(L"[teams] the channel's delta link is no longer good (" + Describe(r) + L"): the next poll reads the channel again");
                }
                _noteProblem(L"the channel could not be read (" + Describe(r) + L")");
                return PollOutcome::Failed;
            }
            const DeltaPage p = ParseDeltaPage(r.body);
            for (const InboundMessage& root : p.roots)
            {
                changed = true;
                try
                {
                    // §15.3: only an install that WORKS acts on the channel. While the start's checks run, a root is looked
                    // at for a legend and kept; a silent install takes nothing (a root handled earlier in this page may have
                    // been the legend, whose newer lease made it silent).
                    bool works = false;
                    bool fullSync = false;
                    {
                        std::lock_guard lk{ _mtx };
                        works = _hold == Hold::Working;
                        fullSync = _fullSync;
                    }
                    if (works)
                    {
                        _noteChangedRoot(root, fullSync); // handled now, or a read that waits for its turn (§15.7)
                    }
                    else
                    {
                        _notWorkingRoot(root);
                    }
                }
                catch (...)
                {
                    // Rule #18; recovery: this root is skipped; its thread is read again when it changes next.
                    LogSwallowedException(L"TeamsService::_pollOnce (a root)");
                }
            }
            // The link is saved after every page: a long first sync resumes from it (a page's next link resumes the sync too).
            const std::wstring next = p.nextLink.empty() ? p.deltaLink : p.nextLink;
            if (next.empty())
            {
                _noteProblem(L"the channel's answer had no link to go on");
                return PollOutcome::Failed;
            }
            bool wentSilent = false;
            {
                std::lock_guard lk{ _mtx };
                if (_hold == Hold::Working)
                {
                    // §15.11: the link is in the store's head row. A link that is the same text leaves the state as it
                    // is, so a poll that changed nothing writes nothing.
                    if (_state.deltaLink != next)
                    {
                        _state.deltaLink = next;
                        _stateDirty = true;
                    }
                    _checkingLink.clear();
                }
                else if (_hold == Hold::Checking)
                {
                    // §15.3: while the start's checks run, the roots this page listed wait in memory (_heldRoots) and are
                    // not handled yet. So the link past them is kept in memory too: a run that ends before they are handled
                    // reads them again at its next start, from the link the state still holds.
                    _checkingLink = next;
                }
                else
                {
                    // Silent since a root of this page (the legend, whose newest lease is another install's), or refused by
                    // the channel's kind meanwhile: the rest of the page was not acted on, so no link moves past it. An
                    // install that works here again reads from the last link it saved while it worked.
                    wentSilent = true;
                }
                if (_problem.rfind(L"the channel", 0) == 0)
                {
                    _problem.clear(); // the channel reads again
                }
            }
            if (wentSilent)
            {
                return PollOutcome::NoReader; // nothing more of the channel is read
            }
            if (p.nextLink.empty())
            {
                // The read reached the channel's present. §15.3: when this run began with no legend in its state, the whole
                // channel was looked through by now — a legend that was there (the oldest one) is adopted, so no second one
                // is posted, and its leases are read at once; with none found, the tick may post one.
                std::wstring adopted;
                std::wstring searchAdopted;
                size_t cardsFound = 0;
                bool cardReadDone = false;
                {
                    std::lock_guard lk{ _mtx };
                    _fullSync = false; // from here on the delta lists CHANGES (§15.8)
                    if (_state.adopting && _hold == Hold::Working && _heldRoots.empty())
                    {
                        // §15.11: the read for this install's cards is done — the whole channel was listed, and every root
                        // of it went through _onChangedRoot (the ones kept while the start's checks ran were handled before
                        // this read went on). The tick takes the cards back as threads at its next pass (_adoptStep), and
                        // new threads are posted again.
                        _state.adopting = false;
                        _stateDirty = true;
                        _adoptDue = true;
                        cardReadDone = true;
                        cardsFound = _adoptCandidates.size();
                        if (_state.searchId.empty() && !_searchCandidateId.empty())
                        {
                            _state.searchId = _searchCandidateId; // the youngest Search root in the channel: no second one is posted
                            searchAdopted = _searchCandidateId;
                        }
                        _searchCandidateId.clear();
                        _searchCandidateMs = 0;
                    }
                    if (!_channelSearched)
                    {
                        _channelSearched = true;
                        if (_state.legendId.empty() && !_legendCandidateId.empty())
                        {
                            _state.legendId = _legendCandidateId;
                            _state.legendCreatedMs = _legendCandidateMs;
                            _stateDirty = true;
                            _legendEditQueued = false;
                            _legendBoardHash = 0; // the adopted legend's board is not this install's: its first edit writes it
                            _pollNow = true; // the next poll reads its leases without waiting out the pace
                            adopted = _legendCandidateId;
                        }
                    }
                }
                if (!adopted.empty())
                {
                    _log(L"[teams] a legend is in the channel already (message " + adopted + L"): it is adopted, and no second one is posted");
                }
                if (cardReadDone)
                {
                    _log(L"[teams] the channel was read for this install's cards: " + std::to_wstring(cardsFound) + L" found that belong to no thread yet" +
                         (searchAdopted.empty() ? std::wstring{} : L"; the Search thread is message " + searchAdopted));
                    _wake(); // the tick takes the cards back now, and posts the threads that waited for this read
                }
                return changed ? PollOutcome::Changed : PollOutcome::Unchanged;
            }
            link = p.nextLink;
        }
        return changed ? PollOutcome::Changed : PollOutcome::Unchanged; // more pages: the next poll goes on from the saved link
    }

    void TeamsService::_noteChangedRoot(const InboundMessage& root, bool fullSync)
    {
        bool waits = false;
        {
            std::lock_guard lk{ _mtx };
            const bool legend = !_state.legendId.empty() && root.id == _state.legendId;
            if (!legend)
            {
                // The roots whose handling READS a thread (_onChangedRoot): the Search thread, a session's thread, a post whose
                // new session is under way (its step), a post whose offer waits.
                bool needsRead = !_state.searchId.empty() && root.id == _state.searchId;
                needsRead = needsRead || _wizardRoots.count(root.id) > 0;
                needsRead = needsRead || std::any_of(_state.threads.begin(), _state.threads.end(), [&root](const auto& entry) { return entry.second.rootId == root.id; });
                needsRead = needsRead || std::any_of(_state.watched.begin(), _state.watched.end(), [&root](const Watched& w) { return w.rootId == root.id; });
                if (needsRead)
                {
                    // One entry per root. A root that changed again while its read waits keeps its place (its arrival number
                    // and the polls it waited) and takes the newer content; a real change takes the place of a second read
                    // that waited for its time.
                    const auto it = std::find_if(_pendingReads.begin(), _pendingReads.end(), [&root](const PendingRead& p) { return p.root.id == root.id; });
                    if (it != _pendingReads.end())
                    {
                        it->root = root;
                        it->notBeforeMs = 0;
                        it->secondRead = false;
                        it->fullSync = it->fullSync && fullSync;
                    }
                    else
                    {
                        PendingRead read;
                        read.root = root;
                        read.arrival = ++_readArrival;
                        read.fullSync = fullSync;
                        _pendingReads.push_back(std::move(read));
                    }
                    waits = true;
                }
            }
        }
        if (!waits)
        {
            // No thread is read for it, or its read cannot wait: the legend (its newest lease says first whether this install
            // may act on anything, §15.3), a second legend, the owner's new post (its step or its offer is a post).
            _onChangedRoot(root);
        }
    }

    void TeamsService::_runThreadReads()
    {
        const int64_t now = TeamsNowMs();
        std::vector<PendingRead> turn; // the reads of this poll, in their order
        {
            std::lock_guard lk{ _mtx };
            if (_hold != Hold::Working)
            {
                _pendingReads.clear(); // an install that does not work reads no thread (§15.3)
                return;
            }
            // What is too old to count leaves: an active thread after its window, a write's end after an hour.
            for (auto it = _threadActiveMs.begin(); it != _threadActiveMs.end();)
            {
                if (now - it->second > kThreadActiveWindowMs)
                {
                    it = _threadActiveMs.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            for (auto it = _threadWriteEndedMs.begin(); it != _threadWriteEndedMs.end();)
            {
                if (now - it->second > kThreadWriteKeepMs)
                {
                    it = _threadWriteEndedMs.erase(it);
                }
                else
                {
                    ++it;
                }
            }
            // The reads that are due (a second read waits for its time), each with what decides its place.
            std::vector<size_t> due;
            std::vector<ThreadReadFacts> facts;
            for (size_t i = 0; i < _pendingReads.size(); ++i)
            {
                const PendingRead& read = _pendingReads[i];
                if (read.notBeforeMs > now)
                {
                    continue;
                }
                const std::wstring& rootId = read.root.id;
                ThreadReadFacts f;
                f.openWatch = std::any_of(_state.watched.begin(), _state.watched.end(),
                                          [&rootId, now](const Watched& w) { return w.rootId == rootId && (w.expiresMs == 0 || w.expiresMs >= now); }) ||
                              std::any_of(_tracks.begin(), _tracks.end(), [&rootId](const PromptTrack& t) { return t.rootId == rootId; });
                f.recentlyActive = _threadActiveMs.count(rootId) > 0;
                f.arrival = read.arrival;
                f.waitedPolls = read.waitedPolls;
                due.push_back(i);
                facts.push_back(f);
            }
            const std::vector<size_t> order = OrderThreadReads(facts);
            std::vector<bool> taken(_pendingReads.size(), false);
            for (size_t k = 0; k < order.size() && k < kThreadReadsPerPoll; ++k)
            {
                const size_t at = due[order[k]];
                turn.push_back(_pendingReads[at]);
                taken[at] = true;
            }
            std::vector<PendingRead> rest;
            for (size_t i = 0; i < _pendingReads.size(); ++i)
            {
                if (taken[i])
                {
                    continue;
                }
                PendingRead keep = std::move(_pendingReads[i]);
                if (keep.notBeforeMs <= now)
                {
                    ++keep.waitedPolls; // it was due and did not fit: after kThreadReadMaxWaitPolls it goes first
                }
                rest.push_back(std::move(keep));
            }
            _pendingReads = std::move(rest);
        }
        for (const PendingRead& read : turn)
        {
            try
            {
                _onChangedRoot(read.root, &read);
            }
            catch (...)
            {
                // Rule #18; recovery: this root's read is lost; its thread is read again when it changes next.
                LogSwallowedException(L"TeamsService::_runThreadReads (a root)");
            }
        }
    }

    void TeamsService::_readSessionThread(const std::wstring& sessionId, const InboundMessage& root, const PendingRead* read)
    {
        // 1. The card's emoji: they came with the delta.
        const bool cardChanged = _rootReactions(sessionId, root);
        // 2. The thread's pages: read and remembered. Nothing of the owner's is handled yet.
        const ThreadRead pages = _readThreadPages(sessionId, root.id);
        // 3. The watched replies' emoji, from the first page where the reply is on it (§15.8). An emoji acts before a reply
        //    written in the same moment, as before.
        const bool watchedChanged = _watchedStep(root.id, pages.ok ? &pages.firstPage : nullptr);
        // 4. The owner's new replies.
        _handleOwnerReplies(sessionId, root.id, pages.owners);
        const int64_t now = TeamsNowMs();
        if (pages.failed)
        {
            // A page could not be read, so nothing of the read was taken. The read is made again at the next poll: the
            // owner's reply in a quiet thread must not wait for that thread's next change.
            const int failures = (read ? read->failedReads : 0) + 1;
            if (failures >= kThreadReadMaxFailures)
            {
                _log(L"[teams] " + ShortId(sessionId) + L" the thread could not be read " + std::to_wstring(failures) + L" times: it is read again when it changes next");
                return;
            }
            std::lock_guard lk{ _mtx };
            const std::wstring& rootId = root.id;
            if (std::none_of(_pendingReads.begin(), _pendingReads.end(), [&rootId](const PendingRead& p) { return p.root.id == rootId; }))
            {
                PendingRead again;
                again.root = root;
                again.arrival = ++_readArrival;
                again.failedReads = failures;
                again.fullSync = read && read->fullSync;
                _pendingReads.push_back(std::move(again));
            }
            return;
        }
        if (!pages.ok)
        {
            return; // the thread is gone: nothing to read again
        }
        // §15.8: a thread that changed and shows nothing new. Graph can list a reply a moment after it reports the change, so
        // the thread is read once more a little later — unless a write of Agentmaster's own explains the change, or the
        // listing was no change report at all (a read of the whole channel), or this read is itself the second one.
        std::lock_guard lk{ _mtx };
        const auto wrote = _threadWriteEndedMs.find(root.id);
        const bool ownWriteSince = wrote != _threadWriteEndedMs.end() && wrote->second >= _prevPollStartMs;
        const bool noSecondRead = read && (read->secondRead || read->fullSync);
        if (!ShouldReadThreadAgain(cardChanged || watchedChanged || pages.unseen > 0, ownWriteSince, noSecondRead))
        {
            return;
        }
        const std::wstring& rootId = root.id;
        if (std::any_of(_pendingReads.begin(), _pendingReads.end(), [&rootId](const PendingRead& p) { return p.root.id == rootId; }))
        {
            return; // the root changed again meanwhile: that read is the second look
        }
        PendingRead again;
        again.root = root;
        again.arrival = ++_readArrival;
        again.notBeforeMs = now + kThreadSecondReadMs;
        again.secondRead = true;
        _pendingReads.push_back(std::move(again));
    }

    void TeamsService::_onChangedRoot(const InboundMessage& root, const PendingRead* read)
    {
        std::wstring sessionId;
        bool legend = false;
        bool search = false;
        std::wstring ownerId;
        std::wstring markers;
        {
            std::lock_guard lk{ _mtx };
            legend = !_state.legendId.empty() && root.id == _state.legendId;
            search = !_state.searchId.empty() && root.id == _state.searchId;
            for (const auto& entry : _state.threads)
            {
                if (entry.second.rootId == root.id)
                {
                    sessionId = entry.first;
                    break;
                }
            }
            ownerId = _owner.id;
            markers = _config.foreignMarkers;
        }
        if (legend)
        {
            _legendReactions(root);
            // §15.3: a reply under the legend changed it, and that reply may be a newer lease (the owner pressed Take over
            // at another install). An install that holds a lease reads the newest one again; a newer lease of another
            // install makes it silent. A mirror that never read a lease has none to lose.
            bool holdsLease = false;
            {
                std::lock_guard lk{ _mtx };
                holdsLease = _leaseDecided && _hold == Hold::Working;
                if (_state.legendCreatedMs == 0 && root.createdMs > 0 && root.id == _state.legendId)
                {
                    // The legend's own time, when the state has none (a state from before the leases): of two legends the
                    // older one is the legend (_legendRival), and that needs both times.
                    _state.legendCreatedMs = root.createdMs;
                    _stateDirty = true;
                }
            }
            if (holdsLease)
            {
                // §15.12: the same read gives the legend's newest replies. The owner's commands under the legend
                // (/defaults, /status, /help) are handled from it — only by an install that still works in the channel.
                json::Value page;
                if (_leaseStep(&page) && page.type == json::Value::Type::Obj)
                {
                    _legendCommands(root.id, page);
                }
            }
            return;
        }
        if (search)
        {
            _searchStep(root); // §9.3: the owner's requests, picks and /clear
            return;
        }
        if (sessionId.empty() && IsLegendRoot(root, ownerId))
        {
            _legendRival(root); // §15.3: a second legend — the older of the two is the legend
            return;
        }
        if (!sessionId.empty())
        {
            // A changed thread: the card's emoji, the watched replies' emoji, then the owner's new replies (§7.2, §15.8).
            _readSessionThread(sessionId, root, read);
            return;
        }
        if (_isRecentOwnPost(L"", root))
        {
            return; // Agentmaster's own root (a card, the legend), read before its answer journaled it (a belt: its sign says so too)
        }
        if (_noteCard(root))
        {
            // §15.11: one of this install's session cards, or a Search root, that belongs to no thread. While the channel is
            // read for them it was kept as a thread to take back; at any other time it is the card of a session whose row
            // left the store, and nothing is done with it.
            return;
        }
        bool wizard = false;
        bool offered = false;
        bool offerEnded = false;
        bool done = false;
        NewRootVerdict verdict = NewRootVerdict::Ignore;
        {
            std::lock_guard lk{ _mtx };
            // A post whose new session is under way: its step's emoji or a typed folder decides (§9.1).
            wizard = _wizardRoots.count(root.id) > 0 ||
                     std::any_of(_state.watched.begin(), _state.watched.end(), [&root](const Watched& w) { return w.kind == MessageKind::Step && w.rootId == root.id; });
            // A post whose offer waits (§15.9): the owner's ✅ or ❌ on the offer decides. The offer's watch names no session.
            const auto isOffer = [&root](const Watched& w) { return w.kind == MessageKind::Backlog && w.sessionId.empty() && w.rootId == root.id; };
            offered = !wizard && std::any_of(_state.watched.begin(), _state.watched.end(), isOffer);
            if (offered && root.deleted)
            {
                // The owner deleted the post: its offer ends with it (nothing is posted under a deleted post).
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), isOffer), _state.watched.end());
                _stateDirty = true;
                offered = false;
                offerEnded = true;
            }
            if (!wizard && !offered && !offerEnded)
            {
                verdict = ClassifyNewRoot(root, ownerId, _runOwnPosts, markers); // the roots this run posted (a root of an earlier run: its sign)
                // Handled once (ChannelState::doneRoots): it had its step or its offer, in this run or in an earlier one.
                done = _state.doneRoots.count(root.id) > 0;
            }
        }
        if (offerEnded)
        {
            LogNav(L"remote teams new post " + root.id + L" -> deleted: its offer ends");
            return;
        }
        if (wizard)
        {
            _wizardStep(root);
            return;
        }
        if (offered)
        {
            _watchedStep(root.id); // the offer's ✅ starts the folder step, its ❌ leaves the post (_watchedAction)
            return;
        }
        if (done || verdict != NewRootVerdict::NewSession)
        {
            return; // a tool's post (its sign or its marker), another user's, a system message, or a post handled before
        }
        // §15.9: what the owner's new post does is decided by its AGE by Graph's clock when it is first read — never by "the
        // delta listed it" (the delta lists an old post again at every reply or reaction under it, and a first sync lists
        // them all), and never by the PC's clock.
        switch (ClassifyAge(root.createdMs, _graphNowMs()))
        {
        case AgeVerdict::Act:
            _startWizard(root); // D-C9: every new post of the owner opens a session, its words the first prompt
            break;
        case AgeVerdict::Offer:
            _offerNewPost(root); // written a while ago: a session is offered, not opened
            break;
        case AgeVerdict::History:
        default:
            break; // older than a day: nothing is posted (a first sync of an old channel offers nothing)
        }
    }

    void TeamsService::_readThreadReplies(const std::wstring& sessionId, const std::wstring& rootId)
    {
        // The two halves in a row. The poll takes the watched replies' emoji between them (_readSessionThread).
        const ThreadRead read = _readThreadPages(sessionId, rootId);
        _handleOwnerReplies(sessionId, rootId, read.owners);
    }

    TeamsService::ThreadRead TeamsService::_readThreadPages(const std::wstring& sessionId, const std::wstring& rootId)
    {
        ThreadRead result;
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        std::vector<SeenReply> seen;
        int64_t floorMs = 0;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                return result;
            }
            // A copy: the pages are read with no lock held, and the memory changes only at the end of a whole read.
            seen = it->second.seen;
            floorMs = it->second.floorMs;
        }
        if (!http)
        {
            return result;
        }
        // 1. The pages (§15.8): newest first, until one holds a reply the thread has seen or one under its floor.
        std::vector<InboundMessage> unseen;
        bool cut = false;
        std::wstring link = RepliesPath(config.teamId, config.channelId, rootId) + L"?$top=" + std::to_wstring(kRepliesPerRead);
        const std::wstring what = L"replies of " + sessionId.substr(0, 8);
        for (int pageNumber = 1;; ++pageNumber)
        {
            GraphResult r;
            if (!_readGet(*http, link, what, r) || !r.Ok())
            {
                // All or nothing: a remembered newer page would end the next read before it reaches the older replies that
                // this read did not get to. Nothing is remembered; the poll reads the thread again (_readSessionThread).
                if (pageNumber > 1)
                {
                    _log(L"[teams] " + ShortId(sessionId) + L" the thread's read stopped at page " + std::to_wstring(pageNumber) + L": nothing of it is taken");
                }
                result.failed = true;
                return result;
            }
            if (pageNumber == 1)
            {
                result.firstPage = MessagesOfPage(r.body); // the newest replies, with their emoji (the watched ones' are read from it)
            }
            ThreadPage page = ReadThreadPage(r.body, seen, floorMs);
            for (InboundMessage& m : page.unseen)
            {
                unseen.push_back(std::move(m));
            }
            if (page.reachedKnown || page.nextLink.empty())
            {
                break;
            }
            if (pageNumber >= kMaxReplyPagesPerRead)
            {
                cut = true; // more new replies than one read follows: the floor moves above the rest (below)
                break;
            }
            link = page.nextLink;
        }
        result.ok = true;
        result.unseen = unseen.size();
        if (unseen.empty())
        {
            return result; // the thread changed for another reason (an edit of the card, an emoji)
        }
        // Oldest first: the order the owner wrote in. A page is newest first, and Graph may list a reply late, so the order
        // is made from the times themselves; equal times keep the order they were read in, reversed with the rest.
        std::reverse(unseen.begin(), unseen.end());
        std::stable_sort(unseen.begin(), unseen.end(), [](const InboundMessage& a, const InboundMessage& b) { return a.createdMs < b.createdMs; });
        // 2. Whose each one is (§15.2), and ALL of them into the thread's memory — before any is handled.
        std::vector<InboundMessage> owners;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                result.ok = false;
                return result; // the thread went while its replies were read (the owner deleted it)
            }
            std::vector<SeenReply> read;
            read.reserve(unseen.size());
            for (const InboundMessage& m : unseen)
            {
                SeenReply r;
                r.id = m.id;
                r.ms = m.createdMs;
                // §15.2's fourth test reads the THREAD's own list (§15.11): the ids of the posts Agentmaster made here whose
                // answers came and that no read has met yet.
                r.kind = ClassifyInbound(m, _owner.id, it->second.ownPosts, _config.foreignMarkers);
                if (r.kind == InboundKind::Owner)
                {
                    owners.push_back(m);
                }
                read.push_back(std::move(r));
            }
            if (cut && unseen.front().createdMs > it->second.floorMs)
            {
                it->second.floorMs = unseen.front().createdMs; // nothing older than the oldest reply read is read later
            }
            RememberSeen(it->second.seen, it->second.floorMs, read);
            // What this read met is in the thread's memory now, and what lies under its floor is never read: neither needs
            // its entry in the list of own posts any more, so the row stays small.
            ForgetReadOwnPosts(it->second.ownPosts, it->second.seen, it->second.floorMs);
            _stateDirty = true;
        }
        if (cut)
        {
            _log(L"[teams] " + ShortId(sessionId) + L" more new replies than one read follows: the older ones are not read");
            _answer(sessionId, ThreadReadCutNoticeHtml());
        }
        if (owners.empty())
        {
            return result; // only Agentmaster's own posts and other tools': remembered, nothing to do
        }
        // 3. Saved before the first one runs: a reply of the owner's runs at most once, also when the app ends right after it
        // was queued (the memory on disk then says it was read; without the save, the next run would queue it a second time).
        try
        {
            _saveState(true);
        }
        catch (...)
        {
            // Rule #18. Recovery: the replies are handled anyway (the tick saves within seconds); only an app that ends in
            // those seconds could read them a second time.
            LogSwallowedException(L"TeamsService::_readThreadPages (save before handling)");
        }
        result.owners = std::move(owners);
        return result;
    }

    void TeamsService::_handleOwnerReplies(const std::wstring& sessionId, const std::wstring& rootId, const std::vector<InboundMessage>& owners)
    {
        for (const InboundMessage& m : owners)
        {
            if (_isRecentOwnPost(rootId, m))
            {
                continue; // Agentmaster's own reply whose sign was not read (a belt under §15.2): never a prompt
            }
            {
                // D-C14: the owner acts — a trigger of the poll's pace, and this thread is active (§15.7).
                std::lock_guard lk{ _mtx };
                const int64_t now = TeamsNowMs();
                _lastOwnerActionMs = now;
                _threadActiveMs[rootId] = now;
            }
            try
            {
                _handleOwnerReply(sessionId, rootId, m);
            }
            catch (...)
            {
                // Rule #18; recovery: this reply is not acted on (it is marked read); the owner can write it again.
                LogSwallowedException(L"TeamsService::_handleOwnerReplies (a reply)");
            }
        }
    }

    // ===== inbound: what the owner's reply does (§7.4, §7.5) =================================================================

    void TeamsService::_handleOwnerReply(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m)
    {
        const std::wstring text = detail::Trim(m.text);
        if (text.empty())
        {
            return; // a picture or a file without words: nothing to send
        }
        // §15.9: its age by Graph's clock, now that it is read for the first time (the thread's memory lets it come here
        // once). Why it is old does not matter — Agentmaster was closed, the PC slept, the reading sign-in was lost: words
        // written a while ago must not run as if they were written now.
        const AgeVerdict age = ClassifyAge(m.createdMs, _graphNowMs());
        if (age == AgeVerdict::History)
        {
            _log(L"[teams] " + ShortId(sessionId) + L" a reply older than a day is history: nothing is done with it");
            return;
        }
        InboundMode inbound = InboundMode::All;
        {
            std::lock_guard lk{ _mtx };
            inbound = _config.inbound;
        }
        if (inbound != InboundMode::All)
        {
            // §15.6: no words written in Teams reach Claude on this PC now (emoji actions only). Said under the reply, so
            // the owner knows why nothing happens; nothing is offered either (an offer's yes would send the words).
            _answer(sessionId, InboundOffReplyHtml());
            return;
        }
        if (age == AgeVerdict::Offer)
        {
            _offerBacklog(sessionId, rootId, m, text); // §7.4: offered, never run
            return;
        }
        // §15.12: while a question dialog of the session is open in this thread, a reply that is no command is the owner's
        // ANSWER — "2: words" for question 2, words alone for the first open question, numbers for options. (A fresh reply
        // only: an old one was offered above. With `teamsInbound` "actions" no words are taken — refused above — and the
        // number emoji still pick.)
        if (text.front() != L'/' && _questionText(sessionId, rootId, m, text))
        {
            return;
        }
        // §15.12 (M15): /btw is read BEFORE the command rules. "/clear btw" starts the btw thread over, and must never be
        // taken for Claude Code's own /clear, which the rules below would queue for the session. Commands only: a reply
        // that merely starts with the words "btw" stays a prompt (allowWords is false).
        if (const Msg::BtwMessage btw = Msg::ParseBtwMessage(text, /*allowWords*/ false); btw.verb != Msg::BtwVerb::None)
        {
            _btwTeams(sessionId, rootId, m.id, btw);
            return;
        }
        const Msg::RemoteCommand cmd = Msg::ParseRemoteCommand(text);
        switch (cmd.kind)
        {
        case Msg::RemoteKind::Text:
        case Msg::RemoteKind::ClaudeCommand:
            _queueTeamsPrompt(sessionId, rootId, m.id, cmd.text.empty() ? text : cmd.text);
            return;
        case Msg::RemoteKind::RefusedNoRecord:
        case Msg::RemoteKind::RefusedLeavesTab:
            _answer(sessionId, RefusedCommandHtml(cmd));
            return;
        default:
            break; // one of Agentmaster's commands
        }
        if (cmd.name == L"steer")
        {
            _steerTeams(sessionId, rootId, m.id, cmd.args);
        }
        else if (cmd.name == L"enter")
        {
            _enterTeams(sessionId, cmd.args);
        }
        else if (cmd.name == L"interrupt")
        {
            _escTeams(sessionId);
        }
        else if (cmd.name == L"deactivate")
        {
            _parkTeams(sessionId, false);
        }
        else if (cmd.name == L"status")
        {
            _statusTeams(sessionId);
        }
        else if (cmd.name == L"queue")
        {
            _queueTeams(sessionId); // §15.9: what waits, and what a waiting reply's emoji do
        }
        else if (cmd.name == L"screen" || cmd.name == L"screenimage")
        {
            _screenTeams(sessionId);
        }
        else if (cmd.name == L"allscreen")
        {
            _allScreenTeams(sessionId, cmd.args);
        }
        else if (cmd.name == L"forksession")
        {
            _forkTeams(sessionId, detail::Trim(cmd.args)); // its argument is a per-launch model, as Telegram's /forksession
        }
        else if (cmd.name == L"newsession")
        {
            _newSessionTeams(sessionId, detail::Trim(cmd.args)); // a new session in this session's folder (Telegram's, in a topic)
        }
        else if (cmd.name == L"note")
        {
            _noteTeams(sessionId, cmd.args); // §15.12: the session's note — shown, written, a line added, removed
        }
        else if (cmd.name == L"retitle")
        {
            _retitleTeams(sessionId, cmd.args); // §15.12: a new title written by AI; the words after it are the wish
        }
        else if (cmd.name == L"help" || cmd.name == L"start")
        {
            _answer(sessionId, TeamsCommandsHelpHtml());
        }
        else
        {
            _answer(sessionId, L"<code>/" + Msg::TgEscapeHtml(cmd.name) + L"</code> is not available in Teams yet.<br>" + TeamsCommandsHelpHtml());
        }
    }

    void TeamsService::_queueTeamsPrompt(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& text)
    {
        // §15.6: the last gate before words from Teams reach a session's queue. Every path that sends them comes here (a
        // reply, an offer's yes, a new post's words), so a mode that allows no words holds whatever asked — and says so.
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            _answer(sessionId, InboundOffReplyHtml());
            return;
        }
        const auto s = _registry->Get(sessionId);
        if (!s || !s->live)
        {
            _answer(sessionId, L"This session is closed: resume it at the PC.");
            return;
        }
        // §21.34's rule: a BARE /add-dir opens a path input at the PC that nobody here can fill — the usage line instead.
        std::wstring addDirArgs;
        if (Msg::ParseAddDirCommandText(text, addDirArgs) && addDirArgs.empty())
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::AddDirUsageHtml()));
            return;
        }
        // Telegram's remote prompt (Messaging.Inbound.cpp _queueRemotePrompt), field by field: the Autorun origin every
        // delivery-evidence rule keys on, the question guard's pass (the owner's words answer an open question), the source.
        QueuedPrompt p;
        p.id = NewSessionId();
        p.text = text;
        p.label = Msg::TgFirstLine(text, 56);
        p.status = PromptStatus::Pending;
        p.gate = PromptGate::OnTurnComplete;
        p.origin = PromptOrigin::Autorun;
        p.guardPattern = std::wstring{ kAnswersQuestionOk };
        p.remoteSource = L"teams:" + (replyId.empty() ? rootId : replyId); // §9.1: a new post's words came from the root itself
        Msg::RemoteWait waits = Msg::RemoteWait::None;
        const bool inserted = _registry->Update(sessionId, [&](SessionInfo& ss) {
            // D30: next in line — before the runner's own planned prompts and every LEFT-OVER remote one, after the fresh
            // remote ones that wait. The Telegram bot's own rule, called, not copied (TEAMS_CHANNEL.md §15.11): a left-over
            // prompt that a Paused runner holds must never block a new message, from either connector.
            const size_t index = Msg::FreshRemoteInsertIndex(ss.queue);
            waits = Msg::RemotePromptWait(ss, index);
            const auto at = ss.queue.insert(ss.queue.begin() + static_cast<std::ptrdiff_t>(index), p);
            if (waits != Msg::RemoteWait::None)
            {
                at->remoteQueuedBusyUnixMs = TeamsNowMs();
            }
        });
        if (!inserted)
        {
            _answer(sessionId, L"This session is closed: resume it at the PC.");
            return;
        }
        const int64_t now = TeamsNowMs();
        {
            std::lock_guard lk{ _mtx };
            _teamsPrompts[sessionId].emplace_back(NormalizePromptTextForCompare(text), now);
            // §8: ❌ on the owner's reply takes the prompt out of the queue while it waits; the watch ends when it is sent. Words
            // that are the root itself (§9.1) get no watch: the root is the card, whose ❌ means nothing.
            if (!replyId.empty())
            {
                Watched w;
                w.messageId = replyId;
                w.rootId = rootId;
                w.kind = MessageKind::QueuedPrompt;
                w.sessionId = sessionId;
                w.payload = p.id;
                w.expiresMs = now + kPromptTrackMaxMs;
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
        }
        if (!replyId.empty())
        {
            // The status emoji go on the owner's reply. Never on the root (§9.1): the card's 👌 would stay there for good (§8).
            // §15.10: none yet — 👀 comes only when the prompt has waited (the follows' step), so one that goes at once costs
            // three calls for its whole follow.
            PromptTrack track;
            track.sessionId = sessionId;
            track.rootId = rootId;
            track.replyId = replyId;
            track.promptId = p.id;
            track.sinceMs = now;
            _trackPrompt(std::move(track));
        }
        LogNav(L"remote teams queue " + ShortId(sessionId) + L" chars=" + std::to_wstring(text.size()));
        _log(L"[teams] " + ShortId(sessionId) + L" queued from Teams (" + std::to_wstring(text.size()) + L" chars" +
             (waits != Msg::RemoteWait::None ? std::wstring{ L"; waits: " } + Msg::RemoteWaitWords(waits) : std::wstring{}) + L")");
        // A dormant tab (restored, parked) is started so the queue can deliver (Telegram's §7.1).
        if (!s->started && !s->external && _hooks.sessionAction)
        {
            try
            {
                _hooks.sessionAction(sessionId, L"start", L"", nullptr);
            }
            catch (...)
            {
                // Rule #18. Recovery: the prompt waits in the queue; it goes when the tab is entered or activated.
                LogSwallowedException(L"TeamsService::_queueTeamsPrompt (start)");
            }
        }
        if (_scheduler)
        {
            _scheduler->RequestAdvance(sessionId);
        }
    }

    void TeamsService::_steerTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& words)
    {
        // §15.6: as _queueTeamsPrompt — no words from Teams are typed into a session while the mode allows none.
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            _answer(sessionId, InboundOffReplyHtml());
            return;
        }
        const auto s = _registry->Get(sessionId);
        // A session the registry no longer knows reads as closed: the same answer as a closed one.
        const Msg::SteerAction action = s ? Msg::DecideSteer(words, s->live, s->started, s->external, s->state, s->pendingBoxState) :
                                            Msg::DecideSteer(words, false, false, false, SessionState::Idle, InputBoxState::Unknown);
        if (action == Msg::SteerAction::Usage || action == Msg::SteerAction::Closed)
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::SteerReplyHtml(action)));
            return;
        }
        std::wstring addDirArgs;
        if (Msg::ParseAddDirCommandText(words, addDirArgs) && addDirArgs.empty())
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::AddDirUsageHtml()));
            return;
        }
        const bool sendNow = action == Msg::SteerAction::Send;
        const int64_t now = TeamsNowMs();
        QueuedPrompt p = Msg::BuildSteerPrompt(NewSessionId(), words, 0, sendNow, now);
        p.remoteSource = L"teams:" + replyId;
        const bool inserted = _registry->Update(sessionId, [&](SessionInfo& ss) {
            ss.queue.insert(ss.queue.begin() + static_cast<std::ptrdiff_t>(Msg::SteerInsertIndex(ss.queue)), p);
        });
        if (!inserted)
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::SteerReplyHtml(Msg::SteerAction::Closed)));
            return;
        }
        {
            std::lock_guard lk{ _mtx };
            _teamsPrompts[sessionId].emplace_back(NormalizePromptTextForCompare(words), now);
        }
        PromptTrack track;
        track.sessionId = sessionId;
        track.rootId = rootId;
        track.replyId = replyId;
        track.promptId = p.id;
        track.sinceMs = now;
        _trackPrompt(std::move(track)); // §15.10: no emoji yet (words that go now show 👨‍💻 first, words that wait show 👀 after 5 s)
        if (sendNow)
        {
            PromptSubmission submission;
            submission.sessionId = sessionId;
            submission.promptId = p.id;
            submission.text = p.text;
            if (!_registry->SubmitPrompt(submission))
            {
                // Declined at once (another delivery owns the input box): the words wait FIRST in the queue instead.
                _registry->RollbackPromptToPending(sessionId, p.id, false);
                _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::SteerDeclinedNoticeHtml(Msg::SteerDecline::BoxHeld)));
            }
            LogNav(L"remote teams /steer " + ShortId(sessionId) + L" chars=" + std::to_wstring(words.size()) + L" -> sent");
        }
        else
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::SteerReplyHtml(action)));
            if (action == Msg::SteerAction::QueueDormant && _hooks.sessionAction)
            {
                try
                {
                    _hooks.sessionAction(sessionId, L"start", L"", nullptr);
                }
                catch (...)
                {
                    // Rule #18. Recovery: the words stay first in the queue; they go when the tab is entered or activated.
                    LogSwallowedException(L"TeamsService::_steerTeams (start)");
                }
            }
            LogNav(L"remote teams /steer " + ShortId(sessionId) + L" chars=" + std::to_wstring(words.size()) + L" -> queued first");
        }
        if (_scheduler)
        {
            _scheduler->RequestAdvance(sessionId);
        }
    }

    void TeamsService::_escTeams(const std::wstring& sessionId)
    {
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        const int64_t now = TeamsNowMs();
        bool tooSoon = false;
        {
            // Two Esc in a row open Claude Code's Rewind menu: one per 3 s for a session; a refused one does not move the clock.
            std::lock_guard lk{ _mtx };
            int64_t& last = _lastEscMs[sessionId];
            tooSoon = now - last < kEscGapMs;
            if (!tooSoon)
            {
                last = now;
            }
        }
        if (tooSoon)
        {
            _answer(sessionId, L"An Esc went moments ago: ask again in a few seconds.");
            return;
        }
        const auto s = _registry->GetWithoutQueue(sessionId);
        const SessionState stateAtAsk = s ? s->state : SessionState::Idle;
        const std::weak_ptr<TeamsService> self = weak_from_this();
        // No window answered (none hosts the tab): the owner is told, never left without a line.
        const auto once = std::make_shared<AnswerOnce>([self, sessionId]() {
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kRemoteEscUnansweredText }));
            }
        });
        LogNav(L"remote teams esc " + ShortId(sessionId) + L" -> asked the hosting window");
        _hooks.sessionAction(sessionId, std::wstring{ Msg::kPressEscAction }, std::wstring{}, [self, sessionId, stateAtAsk, once](std::wstring word) {
            // The hosting window's UI thread: the claim first, so the guard stays silent once a window answered.
            if (!once->Claim())
            {
                return;
            }
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, Msg::TgEscapeHtml(Msg::RemoteEscOutcomeText(Msg::ParseRemoteEscResult(word), stateAtAsk)));
            }
        });
    }

    void TeamsService::_enterTeams(const std::wstring& sessionId, const std::wstring& args)
    {
        if (!args.empty())
        {
            // "/enter fix it" would press Enter on whatever the box holds while the words went nowhere: the usage line instead.
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RemoteEnterUsageHtml()));
            return;
        }
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s || !s->live)
        {
            _answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kRemoteEnterClosedText }));
            return;
        }
        // The record's own checks first (a parked tab, an exited claude, Codex): answered at once, with no window round trip.
        if (const Msg::RemoteEnterResult early = Msg::DecideRemoteEnterTarget(*s); early != Msg::RemoteEnterResult::Pressed)
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RemoteEnterOutcomeHtml(Msg::RemoteEnterAnswer{ early, {} }, s->state)));
            return;
        }
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here."); // a blind Enter is exactly what this command must never write
            return;
        }
        const SessionState stateAtAsk = s->state;
        const std::weak_ptr<TeamsService> self = weak_from_this();
        const auto once = std::make_shared<AnswerOnce>([self, sessionId]() {
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kRemoteEnterUnansweredText }));
            }
        });
        LogNav(L"remote teams /enter " + ShortId(sessionId) + L" -> asked the hosting window");
        _hooks.sessionAction(sessionId, std::wstring{ Msg::kPressEnterAction }, std::wstring{}, [self, sessionId, stateAtAsk, once](std::wstring reply) {
            if (!once->Claim())
            {
                return;
            }
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RemoteEnterOutcomeHtml(Msg::ParseRemoteEnterReply(reply), stateAtAsk)));
            }
        });
    }

    void TeamsService::_enterKeyTeams(const std::wstring& sessionId)
    {
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s || !s->live)
        {
            _answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kRemoteEnterClosedText }));
            return;
        }
        // The record's own verdict first, with the box counted as free (only the hosting window can see it): a press that
        // can reach no claude — a parked tab, an exited claude, a Codex session — is answered at once, with no window asked.
        if (const Msg::RemoteEnterKeyResult early = Msg::DecideRemoteEnterKey(*s, /*boxHeld*/ false); early != Msg::RemoteEnterKeyResult::Pressed)
        {
            LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> " + std::wstring{ Msg::RemoteEnterKeyResultWord(early) });
            _answer(sessionId, EnterKeyOutcomeHtml(Msg::RemoteEnterKeyAnswer{ early, Msg::RemoteEnterKeyScreen::Unknown, {} }, s->state));
            return;
        }
        if (!_hooks.sessionAction)
        {
            // A host without the window round trip (the m5 harness): the window is where the box's owner is judged, and a
            // blind Enter past a delivery would submit its half-typed prompt.
            _answer(sessionId, L"Not available here.");
            return;
        }
        // The conversation hold's gate reads keys while it waits (OBSERVER.md §22): an Enter there starts a second claude on
        // the conversation. Asked before the press is claimed, so this refusal costs no wait before the next one. A check
        // that fails counts as "it waits": the raw key is never written blind.
        bool gateWaits = true;
        try
        {
            gateWaits = ConversationHoldWaits(_profileDir, sessionId);
        }
        catch (...)
        {
            // Rule #18. Recovery: no key is written; the owner presses again.
            LogSwallowedException(L"TeamsService::_enterKeyTeams (the hold's gate)");
        }
        if (gateWaits)
        {
            LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> held (its tab waits at the conversation hold's gate: nothing typed)");
            _answer(sessionId, EnterKeyHeldHtml());
            return;
        }
        // One Enter per kRemoteEnterKeyGapMs, on the MONOTONIC clock (a wall-clock step must neither block an Enter for
        // minutes nor let two through): a double press stays one key, and never goes into whatever the first one opened.
        const int64_t tick = static_cast<int64_t>(::GetTickCount64());
        bool tooSoon = false;
        {
            std::lock_guard lk{ _mtx };
            int64_t& last = _lastEnterKeyMs[sessionId];
            tooSoon = Msg::RemoteEnterKeyTooSoon(last, tick);
            if (!tooSoon)
            {
                last = tick;
            }
        }
        if (tooSoon)
        {
            LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> repeated (within " + std::to_wstring(Msg::kRemoteEnterKeyGapMs / 1000) + L" s of the last Enter)");
            _answer(sessionId, EnterKeyRepeatedHtml());
            return;
        }
        const SessionState stateAtAsk = s->state;
        const std::weak_ptr<TeamsService> self = weak_from_this();
        // Takes the claimed press back (nothing was written): a retry may go at once. Never throws.
        const auto release = [](TeamsService& me, const std::wstring& sid) noexcept {
            try
            {
                std::lock_guard lk{ me._mtx };
                me._lastEnterKeyMs.erase(sid);
            }
            catch (...)
            {
                // Rule #18. Recovery: the stamp stays and expires by itself after kRemoteEnterKeyGapMs.
                LogSwallowedException(L"TeamsService::_enterKeyTeams (release)");
            }
        };
        // No window answered (none hosts the tab): nothing confirmed a press, so the stamp is taken back and the owner is told.
        const auto once = std::make_shared<AnswerOnce>([self, sessionId, release]() {
            if (const auto me = self.lock())
            {
                release(*me, sessionId);
                me->_answer(sessionId, EnterKeyUnansweredHtml());
                LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> no-answer (no window hosts its tab)");
            }
        });
        LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> asked the hosting window");
        // ⚠ kPressEnterKeyAction, never /enter's kPressEnterAction: the two words keep the raw key and the checked Enter apart.
        _hooks.sessionAction(sessionId, std::wstring{ Msg::kPressEnterKeyAction }, std::wstring{}, [self, sessionId, stateAtAsk, once, release](std::wstring reply) {
            // The hosting window's UI thread: the claim first, so the guard stays silent once a window answered.
            if (!once->Claim())
            {
                return;
            }
            if (const auto me = self.lock())
            {
                const Msg::RemoteEnterKeyAnswer answer = Msg::ParseRemoteEnterKeyReply(reply);
                if (answer.result != Msg::RemoteEnterKeyResult::Pressed)
                {
                    release(*me, sessionId); // nothing was written: the retry the answer invites (a busy box) may go at once
                }
                // What the key MET (the window's read right before it): the owner cannot see the PC's screen.
                me->_answer(sessionId, EnterKeyOutcomeHtml(answer, stateAtAsk));
                LogNav(L"remote teams enter-key " + ShortId(sessionId) + L" -> " + std::wstring{ Msg::RemoteEnterKeyResultWord(answer.result) } +
                       (answer.result == Msg::RemoteEnterKeyResult::Pressed ? L" (it met: " + std::wstring{ Msg::RemoteEnterKeyScreenWord(answer.screen) } + L")" : std::wstring{}));
            }
        });
    }

    void TeamsService::_parkTeams(const std::wstring& sessionId, bool cutOffTurn)
    {
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s || !s->live)
        {
            _answer(sessionId, L"This session is closed.");
            return;
        }
        if (!cutOffTurn && Msg::SessionTurnInFlight(*s))
        {
            // Parking cuts a running turn off: the owner decides (M5's confirm on the card's 🌙).
            _answer(sessionId, L"A turn is running: parking the tab now cuts it off. React " + std::wstring{ kEmojiPark } +
                                   L" on the card to park it anyway (you are asked to confirm).");
            return;
        }
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        const std::weak_ptr<TeamsService> self = weak_from_this();
        const auto once = std::make_shared<AnswerOnce>([self, sessionId]() {
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kRemoteParkUnansweredText }));
            }
        });
        LogNav(L"remote teams deactivate " + ShortId(sessionId) + L" -> asked the hosting window" + (cutOffTurn ? L" (a turn may be cut off)" : L""));
        // ⚠ kDeactivateCutOffTurnArg only after the owner's confirm: the window reads any other argument as "at rest only".
        _hooks.sessionAction(sessionId, std::wstring{ Msg::kDeactivateAction }, cutOffTurn ? std::wstring{ Msg::kDeactivateCutOffTurnArg } : std::wstring{},
                             [self, sessionId, once](std::wstring word) {
                                 if (!once->Claim())
                                 {
                                     return;
                                 }
                                 if (const auto me = self.lock())
                                 {
                                     me->_answer(sessionId, Msg::TgEscapeHtml(Msg::RemoteParkOutcomeText(Msg::ParseRemoteParkResult(word))));
                                 }
                             });
    }

    void TeamsService::_offerBacklog(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m, const std::wstring& text)
    {
        // The age is counted with Graph's clock, like the rule that sent the reply here (§15.5): both times are Graph's.
        const std::wstring html = BacklogOfferHtml(text, SpanWord(_graphNowMs() - m.createdMs));
        // The offer is watched once it is posted (its id comes with the answer): M5 acts on the owner's ✅ or ❌ on it.
        _postReply(sessionId, html, AlertKind::None, OutboxPriority::Answer, 0, [this, sessionId, rootId, text](const GraphResult& r) {
            try
            {
                if (!r.Ok())
                {
                    return;
                }
                const std::wstring id = r.body.StrAt(L"id");
                if (id.empty())
                {
                    return;
                }
                Watched w;
                w.messageId = id;
                w.rootId = rootId;
                w.kind = MessageKind::Backlog;
                w.sessionId = sessionId;
                w.payload = text;
                w.expiresMs = TeamsNowMs() + kBacklogOfferMs;
                std::lock_guard lk{ _mtx };
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the offer is posted but not watched: the owner writes the message again.
                LogSwallowedException(L"TeamsService::_offerBacklog (watch)");
            }
        });
        _log(L"[teams] " + ShortId(sessionId) + L" a reply that was old when it was read is offered, not sent");
    }

    void TeamsService::_offerNewPost(const InboundMessage& root)
    {
        const std::wstring prompt = detail::Trim(root.text);
        if (prompt.empty())
        {
            return; // a post without words (a picture alone): no first prompt, so nothing to offer
        }
        bool wordsAllowed = false;
        {
            // Marked first: the offer is made once. Its own reply changes the post, and the delta then lists the post again.
            std::lock_guard lk{ _mtx };
            if (!_state.doneRoots.emplace(root.id, TeamsNowMs()).second)
            {
                return;
            }
            _stateDirty = true;
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            // §15.6: no session is opened from words written in Teams now. Said once under the post (the mark above keeps
            // it at once), and nothing is offered: an offer's yes would open the session.
            _postToRoot(root.id, InboundOffPostHtml(), {});
            LogNav(L"remote teams new post " + root.id + L" -> not offered: teamsInbound allows no words from Teams");
            return;
        }
        // The post's words and link ride the watch (as a folder step's do), so the owner's ✅ starts the step with no second
        // read of the post, in this run or after a restart.
        WizardData data;
        data.prompt = prompt;
        data.webUrl = root.webUrl;
        const std::wstring rootId = root.id;
        const std::wstring payload = WizardPayload(data);
        _postToRoot(rootId, NewPostOfferHtml(SpanWord(_graphNowMs() - root.createdMs)), [this, rootId, payload](const GraphResult& r) {
            try
            {
                const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
                std::lock_guard lk{ _mtx };
                if (id.empty())
                {
                    // The offer did not go: the mark is taken back, so the post's next change offers again (or, when the post
                    // is a day old by then, nothing).
                    _state.doneRoots.erase(rootId);
                    _stateDirty = true;
                    return;
                }
                Watched w;
                w.messageId = id;
                w.rootId = rootId;
                w.kind = MessageKind::Backlog;
                w.payload = payload; // no session: this is what tells the offer under a post from one in a session's thread
                w.expiresMs = TeamsNowMs() + kBacklogOfferMs;
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the offer is posted but not watched: its ✅ does nothing; the owner writes a new post.
                LogSwallowedException(L"TeamsService::_offerNewPost (the offer's watch)");
            }
        });
        LogNav(L"remote teams new post " + rootId + L" -> offered (it was old when it was read)");
    }

    void TeamsService::_answer(const std::wstring& sessionId, const std::wstring& html)
    {
        _postReply(sessionId, html, AlertKind::None, OutboxPriority::Answer, 0);
    }

    void TeamsService::_react(const std::wstring& rootId, const std::wstring& replyId, std::wstring_view emoji, bool set)
    {
        TeamsConfig config;
        {
            std::lock_guard lk{ _mtx };
            if (_reactsBy.empty())
            {
                return; // §4.2: no source can react — the statuses are not shown (the status line names the degradation)
            }
            config = _config;
            if (set)
            {
                // Journaled when queued: the poll may read the reaction before the call's answer, and must never take it for the
                // owner's action (§7.2). In Graph's clock (§15.5): the entry is matched against the time GRAPH writes on the
                // reaction, so a PC clock that is minutes off must not break the match.
                _state.ownReactions.push_back(OwnReaction{ replyId.empty() ? rootId : replyId, NormalizeEmoji(emoji), _graphNowMs() });
                _stateDirty = true;
            }
        }
        OutboxItem item;
        item.priority = OutboxPriority::Answer;
        item.op = GraphOp::React;
        item.method = L"POST";
        item.path = MessagePath(config.teamId, config.channelId, rootId, replyId) + (set ? L"/setReaction" : L"/unsetReaction");
        json::Value body = json::Value::MkObj();
        body.Set(L"reactionType", json::Value::MkStr(std::wstring{ emoji }));
        item.body = std::move(body);
        item.what = set ? L"reaction" : L"reaction removal";
        item.rootId = rootId;
        _enqueue(std::move(item));
    }

    void TeamsService::_trackPrompt(PromptTrack track)
    {
        track.shown.clear(); // nothing is on the reply yet: the follows' step puts the first emoji (PromptStatusToShow)
        std::lock_guard lk{ _mtx };
        _tracks.push_back(std::move(track));
    }

    void TeamsService::_trackStep(int64_t nowMs) noexcept
    {
        try
        {
            std::vector<PromptTrack> tracks;
            {
                std::lock_guard lk{ _mtx };
                tracks = _tracks;
            }
            if (tracks.empty() || !_registry)
            {
                return;
            }
            // One full read per session (the queue's sent prompts are needed), whatever the number of its prompts.
            std::map<std::wstring, std::optional<SessionInfo>> sessions;
            std::vector<std::wstring> ended; // the follows that end (by prompt id)
            std::vector<std::wstring> sent; // the prompts that left the queue's waiting (their ❌ watch ends)
            std::vector<std::pair<std::wstring, std::wstring>> shown; // (prompt id, emoji now shown)
            for (const PromptTrack& t : tracks)
            {
                if (nowMs - t.sinceMs > kPromptTrackMaxMs)
                {
                    ended.push_back(t.promptId);
                    continue;
                }
                auto it = sessions.find(t.sessionId);
                if (it == sessions.end())
                {
                    it = sessions.emplace(t.sessionId, _registry->Get(t.sessionId)).first;
                }
                const std::wstring want = it->second ? PromptReactionFor(*it->second, t.promptId) : std::wstring{};
                if (want.empty())
                {
                    ended.push_back(t.promptId); // the queue no longer holds it (cleared, or the session is gone)
                    continue;
                }
                // §15.10: 👀 only for a prompt that has waited longer than kPromptSeenAfterMs; every other status at once.
                const std::wstring show = PromptStatusToShow(want, t.shown, nowMs - t.sinceMs);
                if (!show.empty() && !SameEmoji(show, t.shown))
                {
                    // One status at a time on the owner's reply: the old one goes, the new one comes.
                    if (!t.shown.empty())
                    {
                        _react(t.rootId, t.replyId, t.shown, false);
                    }
                    _react(t.rootId, t.replyId, show, true);
                    shown.emplace_back(t.promptId, show);
                }
                if (IsFinalPromptReaction(want))
                {
                    ended.push_back(t.promptId);
                }
                if (!SameEmoji(want, kEmojiSeen))
                {
                    sent.push_back(t.promptId); // no longer waiting: its ❌ watch has nothing left to take out
                }
            }
            // Merged back by prompt id: the poll thread may have added follows meanwhile.
            std::lock_guard lk{ _mtx };
            if (!sent.empty() || !ended.empty())
            {
                const auto unwatched = [&](const Watched& w) {
                    return w.kind == MessageKind::QueuedPrompt && (std::find(sent.begin(), sent.end(), w.payload) != sent.end() ||
                                                                   std::find(ended.begin(), ended.end(), w.payload) != ended.end());
                };
                const size_t before = _state.watched.size();
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), unwatched), _state.watched.end());
                _stateDirty = _stateDirty || before != _state.watched.size();
            }
            for (const auto& [promptId, emoji] : shown)
            {
                for (PromptTrack& t : _tracks)
                {
                    if (t.promptId == promptId)
                    {
                        t.shown = emoji;
                    }
                }
            }
            _tracks.erase(std::remove_if(_tracks.begin(), _tracks.end(),
                                         [&ended](const PromptTrack& t) { return std::find(ended.begin(), ended.end(), t.promptId) != ended.end(); }),
                          _tracks.end());
        }
        catch (...)
        {
            // Rule #18. Recovery: the statuses stay as they are this pass; the next pass compares again.
            LogSwallowedException(L"TeamsService::_trackStep");
        }
    }

    bool TeamsService::_consumeTeamsPrompt(const std::wstring& sessionId, const std::wstring& text) noexcept
    {
        try
        {
            const std::wstring compare = NormalizePromptTextForCompare(text);
            const int64_t now = TeamsNowMs();
            std::lock_guard lk{ _mtx };
            const auto it = _teamsPrompts.find(sessionId);
            if (it == _teamsPrompts.end())
            {
                return false;
            }
            auto& list = it->second;
            list.erase(std::remove_if(list.begin(), list.end(), [now](const auto& e) { return now - e.second > kPromptTrackMaxMs; }), list.end());
            for (auto e = list.begin(); e != list.end(); ++e)
            {
                if (e->first == compare)
                {
                    list.erase(e); // consumed: the same words typed again at the PC are posted
                    return true;
                }
            }
            return false;
        }
        catch (...)
        {
            // Rule #18. Recovery: the prompt is posted (a duplicate of the owner's reply at worst).
            LogSwallowedException(L"TeamsService::_consumeTeamsPrompt");
            return false;
        }
    }

    // ===== emoji actions (§8) ================================================================================================

    bool TeamsService::_rootReactions(const std::wstring& sessionId, const InboundMessage& root)
    {
        std::vector<Reaction> added;
        bool changed = false;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                return false;
            }
            // Only what the OWNER added since the last read, minus Agentmaster's own (the journal) and the status emoji.
            const ReactionDiff diff = DiffReactions(it->second.rootReactions, root.reactions);
            added = OwnerReactionsToAct(root.id, diff, _owner.id, _state.ownReactions);
            // Any difference — anyone's emoji, set or removed — explains why the delta listed the thread (§15.8).
            changed = !diff.added.empty() || !diff.removed.empty();
            it->second.rootReactions = root.reactions;
            _stateDirty = true;
        }
        for (const Reaction& r : added)
        {
            try
            {
                // §15.9: only an emoji the legend gives a meaning on a card is an action. Any other emoji of the owner's (a
                // thumb, a heart) is theirs: it is not read, not removed, and nothing is said about it.
                if (ActionForReaction(MessageKind::SessionCard, r.emoji).action == Action::None)
                {
                    continue;
                }
                {
                    // D-C14: the owner acts — a trigger of the poll's pace, and this thread is active (§15.7).
                    std::lock_guard lk{ _mtx };
                    const int64_t now = TeamsNowMs();
                    _lastOwnerActionMs = now;
                    _threadActiveMs[root.id] = now;
                }
                const int64_t graphNow = _graphNowMs();
                if (r.atMs > 0 && ClassifyAge(r.atMs, graphNow) != AgeVerdict::Act)
                {
                    // Added a while ago and read only now (Agentmaster was closed, the PC slept): an action of an old moment
                    // is not run. The emoji is removed, so the card is free for a press now. Both times are Graph's (§15.5).
                    _react(root.id, L"", r.emoji, false);
                    _answer(sessionId, L"<i>An emoji added " + Msg::TgEscapeHtml(SpanWord(graphNow - r.atMs)) + L" ago was not acted on: add it again.</i>");
                    continue;
                }
                _cardAction(sessionId, root.id, r.emoji);
            }
            catch (...)
            {
                // Rule #18; recovery: this emoji is not acted on (it stays on the card; the owner can press again).
                LogSwallowedException(L"TeamsService::_rootReactions (an emoji)");
            }
        }
        return changed;
    }

    void TeamsService::_legendCommands(const std::wstring& legendId, const json::Value& page)
    {
        std::vector<InboundMessage> fresh;
        InboundMode inbound = InboundMode::All;
        {
            std::lock_guard lk{ _mtx };
            // The owner's own replies, not journaled, not signed, newer than the last one handled. The leases and the
            // notices under the legend are Agentmaster's (signed), so they are never among them.
            fresh = NewOwnerReplies(page, _owner.id, _runOwnPosts, _state.legendReadToMs, _config.foreignMarkers);
            inbound = _config.inbound;
        }
        for (const InboundMessage& m : fresh)
        {
            if (_isRecentOwnPost(legendId, m))
            {
                continue; // Agentmaster's own, read before its answer journaled it (a belt: its sign says so too)
            }
            {
                // Handled once, also across a restart: the mark is the state's.
                std::lock_guard lk{ _mtx };
                if (m.createdMs > _state.legendReadToMs)
                {
                    _state.legendReadToMs = m.createdMs;
                    _stateDirty = true;
                }
            }
            const LegendCommand command = ParseLegendCommand(m.text);
            if (command.kind == LegendCommandKind::None)
            {
                continue; // words under the legend that are no command: the owner's own note, left alone
            }
            // §15.9: a command acts only while it is fresh by Graph's clock. One written while Agentmaster was closed is
            // not run hours later (a `/defaults stop all` of yesterday must not end a default made today).
            if (ClassifyAge(m.createdMs, _graphNowMs()) != AgeVerdict::Act)
            {
                continue;
            }
            {
                std::lock_guard lk{ _mtx };
                _lastOwnerActionMs = TeamsNowMs(); // D-C14: the owner acts — a trigger of the poll's pace
            }
            if (inbound != InboundMode::All)
            {
                // §15.6: a command is words written in Teams, and none act now. Said under it (it was read once, above).
                _postToRoot(legendId, InboundOffLegendHtml(), {});
                continue;
            }
            const int64_t now = TeamsNowMs();
            const std::function<std::wstring(int64_t)> whenWord = [](int64_t ms) { return DateClockWord(ms); };
            switch (command.kind)
            {
            case LegendCommandKind::Defaults:
            {
                NewSessionDefaults defaults;
                {
                    std::lock_guard lk{ _mtx };
                    defaults = _state.newSessionDefaults;
                }
                _postToRoot(legendId, DefaultsReportHtml(defaults, now, whenWord), {});
                LogNav(L"remote teams /defaults -> shown");
                break;
            }
            case LegendCommandKind::DefaultsStop:
            {
                NewSessionDefaults defaults;
                bool ended = false;
                {
                    std::lock_guard lk{ _mtx };
                    if (command.all)
                    {
                        for (const WizardStep step : { WizardStep::Folder, WizardStep::Model, WizardStep::Window })
                        {
                            ended = StopNewSessionDefault(_state.newSessionDefaults, step) || ended;
                        }
                    }
                    else
                    {
                        ended = StopNewSessionDefault(_state.newSessionDefaults, command.step);
                    }
                    if (ended)
                    {
                        _stateDirty = true;
                    }
                    defaults = _state.newSessionDefaults;
                }
                _postToRoot(legendId,
                            std::wstring{ ended ? L"<i>Ended.</i><br>" : L"<i>No such default was set.</i><br>" } + DefaultsReportHtml(defaults, now, whenWord),
                            {});
                LogNav(L"remote teams /defaults stop " + (command.all ? std::wstring{ L"all" } : std::wstring{ WizardStepWord(command.step) }) + (ended ? L" -> ended" : L" -> none was set"));
                break;
            }
            case LegendCommandKind::DefaultsUsage:
                _postToRoot(legendId, DefaultsUsageHtml(), {});
                break;
            case LegendCommandKind::Status:
            {
                // What the cog's status line says (who posts, edits, reads and reacts; the newest problem), then the defaults.
                NewSessionDefaults defaults;
                {
                    std::lock_guard lk{ _mtx };
                    defaults = _state.newSessionDefaults;
                }
                _postToRoot(legendId, L"\U0001F4CA " + Msg::TgEscapeHtml(StatusText()) + L"<br>" + DefaultsReportHtml(defaults, now, whenWord), {});
                LogNav(L"remote teams /status (the legend) -> shown");
                break;
            }
            case LegendCommandKind::Help:
                _postToRoot(legendId, LegendHelpHtml(), {});
                break;
            case LegendCommandKind::Unknown:
            default:
                _postToRoot(legendId, L"<code>/" + Msg::TgEscapeHtml(command.name) + L"</code> does nothing under the legend.<br>" + LegendHelpHtml(), {});
                break;
            }
        }
    }

    void TeamsService::_legendReactions(const InboundMessage& root)
    {
        std::vector<Reaction> acts;
        {
            std::lock_guard lk{ _mtx };
            const ReactionDiff diff = DiffReactions(_state.legendReactions, root.reactions);
            acts = OwnerReactionsToAct(root.id, diff, _owner.id, _state.ownReactions);
            _state.legendReactions = root.reactions;
            _stateDirty = true;
        }
        for (const Reaction& r : acts)
        {
            if (ActionForReaction(MessageKind::Legend, r.emoji).action == Action::NewSession)
            {
                // §9.2: a session needs its first prompt, and a new post carries it (D-C9): the ➕ points there. Removed, so a
                // later press is seen as new.
                _react(root.id, L"", r.emoji, false);
                _postToRoot(root.id, L"\U0001F195 To open a session, write a NEW post in this channel: its words are the session's first prompt.", {});
            }
        }
    }

    void TeamsService::_cardAction(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& emoji)
    {
        const ReactionAction ra = ActionForReaction(MessageKind::SessionCard, emoji);
        if (ra.action == Action::None)
        {
            return; // §15.9: not one of the legend's emoji on a card — it is the owner's own, and stays where they put it
        }
        // An emoji that acts is consumed: the card's reactions stay free for the next press (TEAMS.md §15.4).
        _react(rootId, L"", emoji, false);
        LogNav(L"remote teams emoji " + ShortId(sessionId) + L" -> " + ActionWord(ra.action));
        switch (ra.action)
        {
        case Action::Screen:
            _screenTeams(sessionId);
            break;
        case Action::Esc:
            _escTeams(sessionId);
            break;
        case Action::Enter:
            _enterKeyTeams(sessionId); // §15.9: the RAW key, whatever the screen shows (the typed /enter keeps its check)
            break;
        case Action::Wake:
            _wakeTeams(sessionId);
            break;
        case Action::Restart:
            _confirm(sessionId, Action::Restart); // ActionNeedsConfirm: a restart always asks
            break;
        case Action::Park:
        {
            // A park asks only while a turn runs (it would cut the turn off), Telegram's 🌙 rule.
            const auto s = _registry->GetWithoutQueue(sessionId);
            if (s && s->live && ActionNeedsConfirm(Action::Park, Msg::SessionTurnInFlight(*s)))
            {
                _confirm(sessionId, Action::Park);
            }
            else
            {
                _parkTeams(sessionId, false);
            }
            break;
        }
        case Action::Status:
            _statusTeams(sessionId);
            break;
        case Action::AllScreen:
            _allScreenTeams(sessionId, L""); // the default level (Teams has no level picker: /allscreen names another)
            break;
        case Action::Fork:
            _forkTeams(sessionId, L""); // the settings' model (/forksession names another)
            break;
        case Action::RestartNow:
            _autoRestartTeams(sessionId, true); // §15.12: the planned automatic restart, now (no question: the plan's own answer)
            break;
        case Action::StopRestart:
            _autoRestartTeams(sessionId, false); // §15.12: this error is the owner's — no automatic restart
            break;
        default:
            break; // an action no card takes (ActionForReaction names none for a card): nothing more than the removal
        }
    }

    void TeamsService::_confirm(const std::wstring& sessionId, Action a)
    {
        std::wstring title;
        if (const auto s = _registry->GetWithoutQueue(sessionId))
        {
            title = s->title;
        }
        const Action action = a;
        // Watched from its answer on (its id), for 60 s: the owner's ✅ on it runs the action (_watchedAction).
        _postReply(sessionId, ConfirmPostHtml(a, title), AlertKind::None, OutboxPriority::Answer, 0, [this, sessionId, action](const GraphResult& r) {
            try
            {
                if (!r.Ok())
                {
                    return;
                }
                const std::wstring id = r.body.StrAt(L"id");
                if (id.empty())
                {
                    return;
                }
                std::lock_guard lk{ _mtx };
                const auto it = _state.threads.find(sessionId);
                if (it == _state.threads.end())
                {
                    return;
                }
                Watched w;
                w.messageId = id;
                w.rootId = it->second.rootId;
                w.kind = MessageKind::Confirm;
                w.sessionId = sessionId;
                w.payload = ConfirmWord(action);
                w.expiresMs = TeamsNowMs() + kConfirmWindowMs;
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the confirm is posted but not watched: its ✅ does nothing; the owner presses the card again.
                LogSwallowedException(L"TeamsService::_confirm (watch)");
            }
        });
    }

    bool TeamsService::_watchedStep(const std::wstring& rootId, const std::vector<InboundMessage>* page)
    {
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        std::vector<Watched> watched;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            const int64_t now = TeamsNowMs();
            for (const Watched& w : _state.watched)
            {
                if (w.rootId == rootId && (w.expiresMs == 0 || w.expiresMs >= now))
                {
                    watched.push_back(w);
                }
            }
        }
        if (!http || watched.empty())
        {
            return false;
        }
        bool changed = false;
        for (const Watched& w : watched)
        {
            // §15.8: a reply's emoji come with its page. A watched reply that is among the thread's newest replies (the page
            // the caller just read) costs no request; any other one is read by itself.
            InboundMessage m;
            bool onPage = false;
            if (page)
            {
                const auto found = std::find_if(page->begin(), page->end(), [&w](const InboundMessage& x) { return x.id == w.messageId; });
                if (found != page->end())
                {
                    m = *found;
                    onPage = true;
                }
            }
            bool gone = onPage && m.deleted; // listed as deleted: the same as a 404 for a reply read by itself
            if (!onPage)
            {
                GraphResult r;
                if (!_readGet(*http, MessagePath(config.teamId, config.channelId, rootId, w.messageId), L"watched reply", r))
                {
                    return changed; // no source can read
                }
                if (!r.Ok())
                {
                    if (r.httpStatus != 404)
                    {
                        continue; // not read this time: the thread's next change reads it again
                    }
                    gone = true;
                }
                else
                {
                    m = ParseInboundMessage(r.body);
                    gone = m.deleted;
                }
            }
            if (gone)
            {
                // The reply is gone (deleted): its watch goes too.
                {
                    std::lock_guard lk{ _mtx };
                    _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }),
                                         _state.watched.end());
                    _stateDirty = true;
                    _waitingRefusedMs.erase(w.messageId);
                    _preSendAliveMs.erase(w.messageId);
                }
                changed = true;
                if (w.kind == MessageKind::QueuedPrompt)
                {
                    // §15.9: the owner deleted a reply whose prompt still waits: the prompt leaves the queue. Outside the lock
                    // (the registry and the answer take their own).
                    try
                    {
                        _waitingReplyGone(w);
                    }
                    catch (...)
                    {
                        // Rule #18; recovery: the prompt stays in the queue (its watch is gone, so ❌ no longer reaches it): it
                        // is sent when its turn comes, as if the reply had not been deleted.
                        LogSwallowedException(L"TeamsService::_watchedStep (a deleted waiting reply)");
                    }
                }
                continue;
            }
            if (w.kind == MessageKind::QueuedPrompt)
            {
                // §15.9: the owner may have EDITED the reply while its prompt waits: the prompt takes the new words.
                try
                {
                    changed = _waitingReplyLook(w, m) || changed;
                }
                catch (...)
                {
                    // Rule #18; recovery: the prompt keeps its words; the scheduler's check before the send looks again.
                    LogSwallowedException(L"TeamsService::_watchedStep (an edited waiting reply)");
                }
            }
            std::vector<Reaction> acts;
            {
                std::lock_guard lk{ _mtx };
                const auto it = std::find_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; });
                if (it == _state.watched.end())
                {
                    continue; // ended meanwhile (a prompt that was sent)
                }
                const ReactionDiff diff = DiffReactions(it->reactions, m.reactions);
                acts = OwnerReactionsToAct(w.messageId, diff, _owner.id, _state.ownReactions);
                changed = changed || !diff.added.empty() || !diff.removed.empty();
                it->reactions = m.reactions;
                _stateDirty = true;
                if (!acts.empty())
                {
                    // D-C14: the owner acts — a trigger of the poll's pace, and this thread is active (§15.7).
                    const int64_t actedMs = TeamsNowMs();
                    _lastOwnerActionMs = actedMs;
                    _threadActiveMs[rootId] = actedMs;
                }
            }
            for (const Reaction& react : acts)
            {
                const ReactionAction ra = ActionForReaction(w.kind, react.emoji);
                if (ra.action == Action::None)
                {
                    continue;
                }
                if (w.kind == MessageKind::Question)
                {
                    // §15.12: a question's reply takes EVERY pick the owner set since the last read (a question of several
                    // picks takes several), and its watch stays until its dialog ends.
                    try
                    {
                        _questionReaction(w, ra, react.emoji);
                    }
                    catch (...)
                    {
                        // Rule #18; recovery: this pick is lost (its emoji may stay on the reply); the owner sets it again.
                        LogSwallowedException(L"TeamsService::_watchedStep (a question's emoji)");
                    }
                    continue;
                }
                if (w.kind == MessageKind::Step && IsSearchAnswerPayload(w.payload))
                {
                    // §15.12: a search answer takes every pick too (the owner opens the first session, then the third), and
                    // its watch stays until a newer answer replaces it.
                    if (ra.action == Action::Pick)
                    {
                        try
                        {
                            _searchEmojiPick(w, ra.pick, react.emoji);
                        }
                        catch (...)
                        {
                            // Rule #18; recovery: this pick is lost (its emoji may stay on the answer); the owner sets it again.
                            LogSwallowedException(L"TeamsService::_watchedStep (a search answer's emoji)");
                        }
                    }
                    continue;
                }
                if (w.kind == MessageKind::QueuedPrompt && (ra.action == Action::MoveFirst || ra.action == Action::SendNow))
                {
                    // §15.9: ⏫ moves the prompt first and KEEPS the watch — the prompt still waits, so ❌, ⚡, an edit and a
                    // delete of the reply still act on it. ⚡ sends the words now by /steer's path; it ends the watch itself,
                    // and only when the words left the waiting prompt (a refused send keeps prompt and watch).
                    try
                    {
                        if (ra.action == Action::MoveFirst)
                        {
                            _moveFirstTeams(w, react.emoji);
                        }
                        else
                        {
                            _sendNowTeams(w, react.emoji);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18; recovery: the prompt keeps its place (its emoji may stay on the reply); the owner sets it again.
                        LogSwallowedException(L"TeamsService::_watchedStep (a waiting reply's emoji)");
                    }
                    continue;
                }
                if (w.kind == MessageKind::Hold)
                {
                    // §15.12: ▶️ on a conversation hold's notice starts the tab anyway. Its watch is the hold's: it ends when
                    // the tab was started or no longer waits, and a start that could not be written KEEPS it, so the owner
                    // can set the emoji again (_watchedAction would end the watch before it acted).
                    try
                    {
                        const int64_t graphNow = _graphNowMs();
                        if (react.atMs > 0 && ClassifyAge(react.atMs, graphNow) != AgeVerdict::Act)
                        {
                            // §15.9: this watch has no end of its own, so its emoji can be read long after it was set (the PC
                            // slept, the reading sign-in was lost). An emoji of an old moment starts nothing: it is removed,
                            // and the notice is free for a press now. Both times are Graph's (§15.5).
                            _react(w.rootId, w.messageId, react.emoji, false);
                            _answer(w.sessionId, L"<i>An emoji added " + Msg::TgEscapeHtml(SpanWord(graphNow - react.atMs)) + L" ago was not acted on: add it again.</i>");
                        }
                        else
                        {
                            _startHeldTeams(w, react.emoji);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18; recovery: nothing was started (its emoji may stay on the notice); the owner sets it again.
                        LogSwallowedException(L"TeamsService::_watchedStep (a hold notice's emoji)");
                    }
                    break; // one start per read: a second emoji of the same read would only ask again
                }
                try
                {
                    _watchedAction(w, ra.action, react.emoji);
                }
                catch (...)
                {
                    // Rule #18; recovery: the watch has ended without its action; the owner does it again (a command, a card emoji).
                    LogSwallowedException(L"TeamsService::_watchedStep (an action)");
                }
                break; // a watch acts once: its first meaningful emoji decides
            }
        }
        return changed;
    }

    void TeamsService::_watchedAction(const Watched& w, Action a, const std::wstring& emoji)
    {
        // The watch ends FIRST (a second emoji, or the next poll, finds nothing to act on), then the owner's emoji is consumed.
        {
            std::lock_guard lk{ _mtx };
            _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }),
                                 _state.watched.end());
            _stateDirty = true;
        }
        _react(w.rootId, w.messageId, emoji, false);
        LogNav(L"remote teams " + std::wstring{ MessageKindWord(w.kind) } + L" " + ShortId(w.sessionId) + L" -> " + ActionWord(a));
        switch (w.kind)
        {
        case MessageKind::Backlog:
            if (w.sessionId.empty())
            {
                // §15.9: the offer under a NEW POST that was old when it was read (_offerNewPost). ✅ starts the post's folder
                // step from the words and the link the watch carries; ❌ leaves the post as it is.
                if (a == Action::Yes)
                {
                    const WizardData data = ParseWizardPayload(w.payload);
                    InboundMessage post;
                    post.id = w.rootId;
                    post.text = data.prompt;
                    post.webUrl = data.webUrl;
                    _startWizard(post);
                }
                else
                {
                    _postToRoot(w.rootId, L"<i>Left as it is: no session was opened for this post.</i>", {});
                }
            }
            else if (a == Action::Yes)
            {
                _queueTeamsPrompt(w.sessionId, w.rootId, w.messageId, w.payload); // §7.4: the owner's ✅ sends what waited
            }
            else
            {
                _answer(w.sessionId, L"<i>Dropped.</i>");
            }
            break;
        case MessageKind::Confirm:
            if (const std::optional<BtwConfirm> sideQuestion = ParseBtwConfirmPayload(w.payload))
            {
                // §15.12: the confirm of a side question whose session's prompt cache most likely expired — ✅ asks anyway
                // (the last gate for its words is in _askBtwTeams), anything else asks nothing.
                if (a == Action::Yes)
                {
                    _askBtwTeams(w.sessionId, w.rootId, sideQuestion->replyId, sideQuestion->question, true);
                }
                else
                {
                    _answer(w.sessionId, L"<i>Not asked.</i>");
                }
                break;
            }
            if (a == Action::Yes)
            {
                const Action confirmed = ConfirmActionFromWord(w.payload);
                if (confirmed == Action::Restart)
                {
                    _restartTeams(w.sessionId);
                }
                else if (confirmed == Action::Park)
                {
                    _parkTeams(w.sessionId, true); // confirmed: a turn in flight may be cut off
                }
            }
            else
            {
                _answer(w.sessionId, L"<i>Not done.</i>");
            }
            break;
        case MessageKind::QueuedPrompt:
            if (a == Action::No)
            {
                _unqueueTeams(w.sessionId, w.payload);
            }
            break; // ⚡ and ⏫ are handled by _watchedStep itself: they end the watch only when the prompt left the queue
        case MessageKind::ForkChoice:
        {
            // §8 🔀: 1️⃣ "Fork interrupted", 2️⃣ "Fork uninterrupted" (what each launches depends on the question's situation,
            // kept in the payload with the folder, the title and the model); ❌ forks nothing.
            const auto data = ParseForkQuestionPayload(w.payload);
            const auto pick = KeycapNumber(emoji);
            if (a == Action::Pick && data && pick && (*pick == 1 || *pick == 2))
            {
                _launchForkTeams(w.sessionId, *data, ForkChoiceFor(data->situation, *pick == 2));
            }
            else
            {
                _answer(w.sessionId, L"<i>No fork.</i>");
            }
            break;
        }
        default:
            break;
        }
    }

    // ===== Claude's questions, answered from Teams (§15.12) ==================================================================
    //
    // ⚠ No call into the ask registry is made under `_mtx`: the registry calls every connector's listener after a change, and
    // this connector's listener takes `_mtx` (_wake). Each function below copies `_asks` under the lock and calls it outside.

    void TeamsService::SetAskRegistry(std::shared_ptr<AskRegistry> registry) noexcept
    {
        try
        {
            if (registry)
            {
                // Every change of the registry (a request opened, answered, written, released, let go of, gone) wakes the
                // tick, so a question reaches the thread within a moment and not at the tick's next second. Called with no
                // registry lock held.
                const std::weak_ptr<TeamsService> weak = weak_from_this();
                registry->SetListener(kAskConnectorTeams, [weak]() {
                    if (const auto me = weak.lock())
                    {
                        me->_wake();
                    }
                });
            }
            std::shared_ptr<AskRegistry> previous;
            bool running = false;
            {
                std::lock_guard lk{ _mtx };
                previous = std::exchange(_asks, registry);
                running = _running && !_stopping;
            }
            if (previous && previous != registry)
            {
                // A registry replaced (never in the app: it is set once) stops calling this service.
                previous->SetListener(kAskConnectorTeams, {});
                previous->SetAcceptor(kAskConnectorTeams, {});
            }
            if (registry && running)
            {
                _questionsStart(); // the connector runs already: it takes questions at the new registry's door from now on
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: without the listener and the acceptor this connector takes no question — each stays with
            // the PC (and with the Telegram bot, when it runs).
            LogSwallowedException(L"TeamsService::SetAskRegistry");
        }
    }

    void TeamsService::_questionsStart()
    {
        std::shared_ptr<AskRegistry> asks;
        {
            std::lock_guard lk{ _mtx };
            asks = _asks;
            // A stopped run's dialogs are gone with it: their requests were let go of at its stop (_questionsStop), and a
            // watch it saved names a key this run does not have.
            _dialogs.clear();
            _asksSeen.clear();
        }
        if (!asks)
        {
            return;
        }
        const std::weak_ptr<TeamsService> weak = weak_from_this();
        asks->SetAcceptor(kAskConnectorTeams, [weak](const std::wstring& sessionId) {
            const auto me = weak.lock();
            return me && me->_acceptsAsk(sessionId);
        });
    }

    void TeamsService::_questionsStop() noexcept
    {
        try
        {
            std::shared_ptr<AskRegistry> asks;
            {
                std::lock_guard lk{ _mtx };
                asks = _asks;
                _dialogs.clear();
                _asksSeen.clear();
                _approvalAlerts.clear();
            }
            if (!asks)
            {
                return;
            }
            asks->SetAcceptor(kAskConnectorTeams, {}); // from now on this connector takes no question at the door
            size_t open = 0;
            for (const AskEntryInfo& e : asks->Snapshot(kAskConnectorTeams))
            {
                // Withdraw, never Release: the connector's stop is no fact about the dialog. A question the Telegram bot
                // also shows stays open there; one only this connector held goes back to the PC ("{}").
                if (asks->Withdraw(e.id, kAskConnectorTeams, L"the Teams connector stopped") && e.state == AskEntryState::Open)
                {
                    ++open;
                }
            }
            if (open > 0)
            {
                _log(L"[teams] stopped: " + std::to_wstring(open) + L" open question(s) let go of (each stays with the PC, or with the Telegram bot when it shows it)");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: a request not let go of here ends when its hook ends (its claude exits, or a day passes);
            // its dialog at the PC works all the same.
            LogSwallowedException(L"TeamsService::_questionsStop");
        }
    }

    bool TeamsService::_acceptsAsk(const std::wstring& sessionId) const noexcept
    {
        try
        {
            if (sessionId.empty() || !_registry)
            {
                return false;
            }
            {
                std::lock_guard lk{ _mtx };
                // It WORKS in its channel (§15.3: a silent install shows nothing; a run that stops takes nothing more),
                // something posts and something reads (the owner's picks come as emoji that the poll reads), and Teams may
                // act at all (§15.6: a mirror takes nothing the owner does). Whether the connector runs at all is the
                // acceptor's own presence: the start sets it, the stop removes it.
                if (_stopping || _hold != Hold::Working || _config.inbound == InboundMode::None || _postsBy.empty() || _readsBy.empty())
                {
                    return false;
                }
            }
            // The lean read (no queue copy): an ask worker asks this for every question of every Claude session of the
            // machine that carries the hook.
            const auto s = _registry->GetWithoutQueue(sessionId);
            return s && s->live && s->kind == AgentKind::Claude;
        }
        catch (...)
        {
            // Rule #18. Recovery: refused — the helper hears "{}" (unless the Telegram bot takes it) and the PC answers.
            LogSwallowedException(L"TeamsService::_acceptsAsk");
            return false;
        }
    }

    TeamsService::QuestionDialog* TeamsService::_findDialogLocked(std::wstring_view key) noexcept
    {
        for (QuestionDialog& d : _dialogs)
        {
            if (d.key == key)
            {
                return &d;
            }
        }
        return nullptr;
    }

    void TeamsService::_closeQuestionDialogLocked(QuestionDialog& d, QuestionDialog::Phase to, int64_t nowMs)
    {
        if (d.phase == QuestionDialog::Phase::Ended)
        {
            return;
        }
        d.phase = to;
        if (to == QuestionDialog::Phase::Ended)
        {
            d.endedMs = nowMs;
        }
        // Its replies take no emoji any more: their watches go, so an emoji set later costs no read and runs nothing. The
        // payload of each is "<key>:…", and no other dialog's key starts with "<key>:" (a key holds no colon).
        const std::wstring prefix = d.key + L":";
        const size_t before = _state.watched.size();
        _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(),
                                            [&prefix](const Watched& w) {
                                                return w.kind == MessageKind::Question && w.payload.compare(0, prefix.size(), prefix) == 0;
                                            }),
                             _state.watched.end());
        if (_state.watched.size() != before)
        {
            _stateDirty = true;
        }
    }

    void TeamsService::_questionsStep(int64_t nowMs, bool works) noexcept
    {
        try
        {
            std::shared_ptr<AskRegistry> asks;
            {
                std::lock_guard lk{ _mtx };
                asks = _asks;
            }
            if (!asks)
            {
                return;
            }
            const std::vector<AskEntryInfo> entries = asks->Snapshot(kAskConnectorTeams);
            if (!works)
            {
                // §15.3 / §15.4: an install that went silent, or whose channel refused it, shows nothing — so it holds no
                // question. Each request goes back to the PC, or stays with the Telegram bot when it shows it.
                for (const AskEntryInfo& e : entries)
                {
                    asks->Withdraw(e.id, kAskConnectorTeams, L"this install does not work in its channel now");
                }
                std::lock_guard lk{ _mtx };
                for (QuestionDialog& d : _dialogs)
                {
                    d.registryDone = true;
                    _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                }
                _asksSeen.clear();
                _approvalAlerts.clear();
                return;
            }
            // 1. Every request this run has not looked at becomes a dialog in its session's thread.
            for (const AskEntryInfo& e : entries)
            {
                if (e.state != AskEntryState::Open)
                {
                    continue; // answered, released or gone before a dialog was made: nothing to show
                }
                bool seen = false;
                std::wstring rootId;
                {
                    std::lock_guard lk{ _mtx };
                    seen = _asksSeen.count(e.id) > 0;
                    if (!seen)
                    {
                        if (const auto it = _state.threads.find(e.sessionId); it != _state.threads.end())
                        {
                            rootId = it->second.rootId;
                        }
                    }
                }
                if (seen)
                {
                    continue;
                }
                std::optional<Msg::AskRequest> request;
                try
                {
                    request = Msg::ParseAskRequestLine(e.requestLine);
                }
                catch (...)
                {
                    // Rule #18. Recovery: the request reads as unreadable below, and its dialog stays with the PC.
                    LogSwallowedException(L"TeamsService::_questionsStep (parse a request)");
                    request.reset();
                }
                if (!request || request->questions.empty())
                {
                    // A FACT about the request (the Telegram bot reads it with the same parser): released for everyone.
                    asks->Release(e.id, L"its questions could not be read");
                    {
                        std::lock_guard lk{ _mtx };
                        _asksSeen.insert(e.id);
                    }
                    _log(L"[teams] " + ShortId(e.sessionId) + L" question " + std::to_wstring(e.id) + L": its questions could not be read; the dialog stays with the PC");
                    continue;
                }
                if (rootId.empty())
                {
                    if (nowMs - e.openedMs >= kQuestionNoThreadMs)
                    {
                        // Only THIS connector cannot show it (no thread): let go of, never released for the other one.
                        asks->Withdraw(e.id, kAskConnectorTeams, L"its session has no thread");
                        {
                            std::lock_guard lk{ _mtx };
                            _asksSeen.insert(e.id);
                        }
                        _log(L"[teams] " + ShortId(e.sessionId) + L" question " + std::to_wstring(e.id) + L": its session has no thread after " +
                             std::to_wstring(kQuestionNoThreadMs / 1000) + L" s; this connector lets go of it");
                    }
                    continue; // its thread may be in the making (a session that just became busy gets one at the threads' pass)
                }
                {
                    std::lock_guard lk{ _mtx };
                    _asksSeen.insert(e.id);
                }
                _openQuestionDialog(e, std::move(*request), rootId, nowMs);
            }
            // 2. Every dialog follows its request, its session and its thread. The sessions are read with no lock held.
            std::vector<std::wstring> waiting;
            {
                std::lock_guard lk{ _mtx };
                for (const QuestionDialog& d : _dialogs)
                {
                    if (d.phase != QuestionDialog::Phase::Ended)
                    {
                        waiting.push_back(d.sessionId);
                    }
                }
            }
            std::set<std::wstring> sessionsEnded;
            for (const std::wstring& sessionId : waiting)
            {
                const auto s = _registry->GetWithoutQueue(sessionId);
                if (!s || !s->live)
                {
                    sessionsEnded.insert(sessionId); // the tab closed, or its claude exited: nothing can answer its dialog
                }
            }
            // What is owed to the registry, to the owner and to the log, carried out after the lock.
            std::vector<std::pair<uint64_t, std::wstring>> release; // a fact about the dialog: for every connector
            std::vector<std::pair<uint64_t, std::wstring>> withdraw; // this connector's own reason
            std::vector<uint64_t> forget;
            std::vector<std::pair<std::wstring, std::wstring>> say; // (session, Teams HTML)
            std::vector<std::wstring> logs;
            {
                std::lock_guard lk{ _mtx };
                for (QuestionDialog& d : _dialogs)
                {
                    if (d.phase == QuestionDialog::Phase::Ended)
                    {
                        continue;
                    }
                    const auto entry = std::find_if(entries.begin(), entries.end(), [&d](const AskEntryInfo& e) { return e.id == d.askId; });
                    const std::wstring name = L"[teams] " + ShortId(d.sessionId) + L" question " + std::to_wstring(d.askId) + L": ";
                    if (entry == entries.end())
                    {
                        // No longer this connector's (it was let go of): nothing more is owed to the registry.
                        d.registryDone = true;
                        _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                        logs.push_back(name + L"ended (its request is no longer held here)");
                        continue;
                    }
                    switch (entry->state)
                    {
                    case AskEntryState::Open:
                    {
                        const auto thread = _state.threads.find(d.sessionId);
                        const bool threadGone = thread == _state.threads.end() || thread->second.rootId != d.rootId;
                        if (sessionsEnded.count(d.sessionId) > 0)
                        {
                            release.emplace_back(d.askId, L"its session ended");
                            d.registryDone = true;
                            _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                            logs.push_back(name + L"ended (its session ended)");
                        }
                        else if (threadGone)
                        {
                            withdraw.emplace_back(d.askId, L"its thread is gone");
                            d.registryDone = true;
                            _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                            logs.push_back(name + L"ended (its thread is gone; this connector lets go of it)");
                        }
                        break;
                    }
                    case AskEntryState::Answered:
                        break; // a reply waits for the hook's worker: the request's next state says what came of it
                    case AskEntryState::Delivered:
                        // A decision went to Claude Code: this connector's own, or the other one's — which the mirror's
                        // answer line then names (§15.12: "the other connector shows who answered").
                        d.byTeams = entry->answeredBy == kAskConnectorTeams;
                        d.elsewhere = AskAnsweredWhere(entry->answeredBy, kAskConnectorTeams);
                        d.decisionMs = d.byTeams && d.sentMs > 0 ? d.sentMs : entry->changedMs;
                        _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                        logs.push_back(name + (d.byTeams ? std::wstring{ d.cancelled ? L"cancelled from Teams" : L"answered from Teams" } :
                                                           L"answered " + (d.elsewhere.empty() ? std::wstring{ L"elsewhere" } : d.elsewhere)));
                        break;
                    case AskEntryState::Released:
                        _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                        logs.push_back(name + L"ended (" + (entry->why.empty() ? std::wstring{ L"released" } : entry->why) + L")");
                        break;
                    case AskEntryState::Gone:
                    default:
                        if (d.phase == QuestionDialog::Phase::Sent && !d.cancelled)
                        {
                            // The decision could not be written: the hook had ended (the PC answered or closed the dialog
                            // in that moment). The owner is told, so that an answer never goes missing without a word.
                            say.emplace_back(d.sessionId, L"<i>Your answer did not reach Claude Code: the question was answered or closed at the PC meanwhile.</i>");
                        }
                        _closeQuestionDialogLocked(d, QuestionDialog::Phase::Ended, nowMs);
                        logs.push_back(name + L"ended (" + (entry->why.empty() ? std::wstring{ L"its hook ended" } : entry->why) + L")");
                        break;
                    }
                }
                // 3. Ended dialogs past their keep time go; what the registry no longer lists leaves the "seen" set (an id
                // is never used again); and the registry's finished requests that no open dialog needs are done with.
                _dialogs.erase(std::remove_if(_dialogs.begin(), _dialogs.end(),
                                              [nowMs](const QuestionDialog& d) { return d.phase == QuestionDialog::Phase::Ended && nowMs - d.endedMs >= kQuestionKeepMs; }),
                               _dialogs.end());
                for (auto it = _asksSeen.begin(); it != _asksSeen.end();)
                {
                    const uint64_t id = *it;
                    const bool listed = std::any_of(entries.begin(), entries.end(), [id](const AskEntryInfo& e) { return e.id == id; });
                    it = listed ? std::next(it) : _asksSeen.erase(it);
                }
                for (const AskEntryInfo& e : entries)
                {
                    const bool finished = e.state != AskEntryState::Open && e.state != AskEntryState::Answered;
                    const bool needed = std::any_of(_dialogs.begin(), _dialogs.end(), [&e](const QuestionDialog& d) {
                        return d.askId == e.id && d.phase != QuestionDialog::Phase::Ended;
                    });
                    if (finished && !needed)
                    {
                        forget.push_back(e.id);
                    }
                }
            }
            for (const auto& [id, why] : release)
            {
                asks->Release(id, why);
            }
            for (const auto& [id, why] : withdraw)
            {
                asks->Withdraw(id, kAskConnectorTeams, why);
            }
            for (const uint64_t id : forget)
            {
                asks->Forget(id, kAskConnectorTeams);
            }
            for (const auto& [sessionId, html] : say)
            {
                _answer(sessionId, html);
            }
            for (const std::wstring& line : logs)
            {
                _log(line);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the next tick runs the whole pass again (a dialog's state is kept; a request not looked
            // at yet is looked at then).
            LogSwallowedException(L"TeamsService::_questionsStep");
        }
    }

    void TeamsService::_openQuestionDialog(const AskEntryInfo& entry, Msg::AskRequest request, const std::wstring& rootId, int64_t nowMs)
    {
        QuestionDialog d;
        d.askId = entry.id;
        d.sessionId = entry.sessionId;
        d.rootId = rootId;
        d.toolInput = std::move(request.toolInput);
        d.answers.questions = std::move(request.questions);
        d.answers.choices.resize(d.answers.questions.size());
        d.signature = Msg::AskQuestionsSignature(d.answers.questions);
        d.openedMs = entry.openedMs;
        const std::wstring sessionId = d.sessionId;
        const size_t count = d.answers.questions.size();
        std::vector<std::wstring> replies;
        replies.reserve(count);
        for (size_t i = 0; i < count; ++i)
        {
            replies.push_back(AskQuestionPostHtml(d.answers.questions[i], i, count));
        }
        std::wstring key;
        {
            std::lock_guard lk{ _mtx };
            d.key = MakeQuestionKey(_startedMs, d.askId);
            key = d.key;
            _dialogs.push_back(std::move(d));
        }
        // The transcript FIRST: what stands before the question in the transcript (the turn's prompt; with `teamsVerbose`
        // the remarks and the tool lines) is in the thread before the question's replies, and the mirror's question item
        // finds the dialog — made above — and posts nothing for it. The question's line is in the file by now: Claude Code
        // starts the hook 0.10-0.25 s after it writes the line (INTERACTIVE_TOOLS.md §10.2).
        try
        {
            if (const auto s = _registry->GetWithoutQueue(sessionId))
            {
                _mirrorStep(*s, nowMs);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the question's replies are posted all the same; the mirror's next pass brings what it
            // had to say (after them, at worst).
            LogSwallowedException(L"TeamsService::_openQuestionDialog (the transcript)");
        }
        bool alert = true;
        {
            std::lock_guard lk{ _mtx };
            ThreadRuntime& rt = _runtime[sessionId];
            // One alert per "needs you" (§6.4): an approval notice that went moments ago was about this very dialog (its
            // picture shows it), so the questions follow it without a second alert.
            alert = rt.lastApprovalAlertMs == 0 || nowMs - rt.lastApprovalAlertMs > kNeedsYouQuietMs;
            rt.lastNeedsYouMs = nowMs; // the approval notice of this moment stays quiet (_approvalStep)
            _approvalAlerts.erase(sessionId); // a notice that still waited for its picture: the dialog is the alert
        }
        for (size_t i = 0; i < count; ++i)
        {
            const std::wstring payload = QuestionWatchPayload(key, i);
            _postReply(sessionId, replies[i], (i == 0 && alert) ? AlertKind::NeedsYou : AlertKind::None, OutboxPriority::Alert, 0,
                       [this, sessionId, rootId, key, payload](const GraphResult& r) {
                           // The reply is watched from its answer on (its id): the owner's number emoji on it pick.
                           try
                           {
                               if (!r.Ok())
                               {
                                   return; // not posted: this question takes typed replies and the PC's dialog only
                               }
                               const std::wstring id = r.body.StrAt(L"id");
                               if (id.empty())
                               {
                                   return;
                               }
                               std::lock_guard lk{ _mtx };
                               const QuestionDialog* dialog = _findDialogLocked(key);
                               if (!dialog || dialog->phase != QuestionDialog::Phase::Open)
                               {
                                   return; // answered or gone before its reply was posted: nothing to watch
                               }
                               Watched w;
                               w.messageId = id;
                               w.rootId = rootId;
                               w.kind = MessageKind::Question;
                               w.sessionId = sessionId;
                               w.payload = payload;
                               w.expiresMs = TeamsNowMs() + kQuestionWatchMs;
                               _state.watched.push_back(std::move(w));
                               _stateDirty = true;
                           }
                           catch (...)
                           {
                               // Rule #18. Recovery: the reply is posted but not watched: its emoji do nothing, and the
                               // owner answers by a typed reply or at the PC.
                               LogSwallowedException(L"TeamsService::_openQuestionDialog (watch)");
                           }
                       });
        }
        // The answers step, for several questions or a question of several picks (nothing for a dialog without one).
        _showQuestionStep(key);
        _log(L"[teams] " + ShortId(sessionId) + L" question " + std::to_wstring(entry.id) + L": shown in its thread (" + std::to_wstring(count) + L" question(s)" +
             (alert ? L"" : L", no alert: the approval notice alerted moments ago") + L")");
    }

    void TeamsService::_showQuestionStep(const std::wstring& key)
    {
        TeamsConfig config;
        Owner owner;
        std::wstring sessionId;
        std::wstring rootId;
        std::wstring stepId;
        std::wstring html;
        bool edit = false;
        {
            std::lock_guard lk{ _mtx };
            QuestionDialog* d = _findDialogLocked(key);
            if (!d || d->phase != QuestionDialog::Phase::Open || !QuestionDialogHasStep(d->answers.questions))
            {
                return;
            }
            html = QuestionStepHtml(d->answers);
            if (html == d->stepHtml)
            {
                return; // the step shows these answers already (or will, once its queued write is answered)
            }
            if (d->stepPosting)
            {
                d->stepStale = true; // its post is on its way: shown anew when its id is known (the post's answer)
                return;
            }
            d->stepHtml = html;
            sessionId = d->sessionId;
            rootId = d->rootId;
            stepId = d->stepId;
            // An edit keeps ONE step in the thread; without a source that can edit (§4.2) the step is posted anew.
            edit = !stepId.empty() && !_editsBy.empty();
            if (!edit)
            {
                d->stepPosting = true;
            }
            config = _config;
            owner = _owner;
        }
        if (edit)
        {
            OutboxItem item;
            item.priority = OutboxPriority::Answer;
            item.op = GraphOp::Edit;
            item.method = L"PATCH";
            item.path = MessagePath(config.teamId, config.channelId, rootId, stepId);
            item.body = BuildPostJson(html, L"", AlertKind::None, owner); // a reply has no subject to keep
            item.what = L"answers step in " + sessionId.substr(0, 8);
            item.rootId = rootId;
            {
                // An edit of this step that still waits in the outbox is superseded: the newer body says everything it
                // said. So several picks that one poll read (three emoji set in a row) cost ONE edit, not one each.
                std::lock_guard lk{ _mtx };
                const std::wstring& stepPath = item.path;
                _outbox.erase(std::remove_if(_outbox.begin(), _outbox.end(), [&stepPath](const OutboxItem& queued) { return queued.op == GraphOp::Edit && queued.path == stepPath; }),
                              _outbox.end());
            }
            _enqueue(std::move(item));
            return;
        }
        _postReply(sessionId, html, AlertKind::None, OutboxPriority::Alert, 0, [this, sessionId, rootId, key](const GraphResult& r) {
            try
            {
                bool again = false;
                {
                    std::lock_guard lk{ _mtx };
                    QuestionDialog* d = _findDialogLocked(key);
                    if (!d)
                    {
                        return;
                    }
                    d->stepPosting = false;
                    const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
                    if (id.empty())
                    {
                        d->stepHtml.clear(); // not posted: the next change of the answers posts it again
                    }
                    else if (d->phase == QuestionDialog::Phase::Open)
                    {
                        // Every step reply of a dialog is watched (an older one stays in the thread when no source can
                        // edit): its ✅ sends the answers as they are NOW, its ❌ cancels.
                        d->stepId = id;
                        Watched w;
                        w.messageId = id;
                        w.rootId = rootId;
                        w.kind = MessageKind::Question;
                        w.sessionId = sessionId;
                        w.payload = QuestionStepPayload(key);
                        w.expiresMs = TeamsNowMs() + kQuestionWatchMs;
                        _state.watched.push_back(std::move(w));
                        _stateDirty = true;
                    }
                    again = d->stepStale && d->phase == QuestionDialog::Phase::Open;
                    d->stepStale = false;
                }
                if (again)
                {
                    _showQuestionStep(key); // the answers changed while the post was on its way
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: the step is posted but not watched (or not shown anew): the owner's next pick
                // shows it again, and a typed reply and the PC's dialog still answer.
                LogSwallowedException(L"TeamsService::_showQuestionStep (answer)");
            }
        });
    }

    void TeamsService::_questionReaction(const Watched& w, const ReactionAction& ra, const std::wstring& emoji)
    {
        // The owner's emoji is consumed first: the reply's reactions stay free for the next press — a number set again
        // on a question of several picks takes that pick out.
        _react(w.rootId, w.messageId, emoji, false);
        const std::optional<QuestionWatchRef> ref = ParseQuestionWatchPayload(w.payload);
        QuestionAct act;
        bool known = false;
        bool over = false;
        bool send = false;
        bool cancel = false;
        std::wstring key;
        std::wstring where;
        {
            std::lock_guard lk{ _mtx };
            QuestionDialog* d = ref ? _findDialogLocked(ref->key) : nullptr;
            if (!d)
            {
                // Not a dialog of this run (an earlier run's question, whose request ended with that run): its watch goes.
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }),
                                     _state.watched.end());
                _stateDirty = true;
            }
            else
            {
                known = true;
                key = d->key;
                if (d->phase != QuestionDialog::Phase::Open)
                {
                    over = true; // its decision is on its way, or it ended a moment ago (this emoji was read with the same page)
                    where = (d->phase == QuestionDialog::Phase::Sent || d->byTeams) ? std::wstring{ L"from Teams" } : d->elsewhere;
                }
                else if (ra.action == Action::Yes)
                {
                    send = true;
                }
                else if (ra.action == Action::No)
                {
                    cancel = true;
                }
                else if (ra.action == Action::Pick && !ref->step)
                {
                    act = ApplyQuestionPick(d->answers, ref->question, ra.pick);
                }
                // A number on the answers step means nothing (the step takes ✅ and ❌): the emoji is consumed, no more.
            }
        }
        LogNav(L"remote teams question " + ShortId(w.sessionId) + L" -> " + ActionWord(ra.action) +
               (!known ? L" (not a question of this run)" : over ? L" (too late)" : L""));
        if (!known)
        {
            _answer(w.sessionId, QuestionNotOpenHtml());
            return;
        }
        if (over)
        {
            _answer(w.sessionId, QuestionTooLateHtml(where));
            return;
        }
        if (send || cancel)
        {
            _sendQuestionAnswers(key, cancel);
            return;
        }
        _afterQuestionAct(key, w.sessionId, act);
    }

    bool TeamsService::_questionText(const std::wstring& sessionId, const std::wstring& rootId, const InboundMessage& m, const std::wstring& text)
    {
        QuestionAct act;
        std::wstring key;
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            // The session's oldest open dialog in this thread (Claude Code shows one dialog at a time).
            QuestionDialog* d = nullptr;
            for (QuestionDialog& x : _dialogs)
            {
                if (x.sessionId == sessionId && x.rootId == rootId && x.phase == QuestionDialog::Phase::Open)
                {
                    d = &x;
                    break;
                }
            }
            if (!d)
            {
                return false; // no dialog is open: the reply is a prompt or a command, as always
            }
            key = d->key;
            // §15.6: the last gate before words written in Teams reach Claude through a dialog — as _queueTeamsPrompt is
            // for a prompt. The caller holds the same rule; this one holds whatever reaches the dialog another way.
            wordsAllowed = _config.inbound == InboundMode::All;
            if (wordsAllowed)
            {
                act = ApplyQuestionReply(d->answers, ParseQuestionReply(text, d->answers.questions.size()));
            }
        }
        if (!wordsAllowed)
        {
            _answer(sessionId, InboundOffReplyHtml());
            LogNav(L"remote teams question " + ShortId(sessionId) + L" -> typed reply not taken: teamsInbound allows no words from Teams");
            return true;
        }
        // The owner's words stay out of the log: only what became of the reply.
        LogNav(L"remote teams question " + ShortId(sessionId) + L" -> typed reply " + (act.changed ? L"taken" : L"not taken"));
        if (act.changed)
        {
            _react(rootId, m.id, kEmojiDone, true); // on the owner's reply: its words, or its numbers, were taken
        }
        _afterQuestionAct(key, sessionId, act);
        return true;
    }

    void TeamsService::_afterQuestionAct(const std::wstring& key, const std::wstring& sessionId, const QuestionAct& act)
    {
        if (!act.say.empty())
        {
            _answer(sessionId, act.say);
        }
        if (!act.changed)
        {
            return;
        }
        if (act.send)
        {
            _sendQuestionAnswers(key, false); // one question, one pick: answered at once, as Enter does in the PC's dialog
            return;
        }
        _showQuestionStep(key);
    }

    void TeamsService::_sendQuestionAnswers(const std::wstring& key, bool cancel)
    {
        std::shared_ptr<AskRegistry> asks;
        uint64_t askId = 0;
        std::wstring sessionId;
        QuestionDecision decision;
        size_t answered = 0;
        size_t count = 0;
        {
            std::lock_guard lk{ _mtx };
            asks = _asks;
            QuestionDialog* d = _findDialogLocked(key);
            if (!d || d->phase != QuestionDialog::Phase::Open)
            {
                return; // sent or ended meanwhile (two emoji of one read): nothing more to send
            }
            askId = d->askId;
            sessionId = d->sessionId;
            count = d->answers.questions.size();
            answered = AnsweredQuestionCount(d->answers);
            if (cancel)
            {
                // The PC's Esc: Claude Code's own STOP rejection with `interrupt` — the turn ends and Claude waits.
                decision.line = Msg::BuildAskDeclineLine();
            }
            else
            {
                decision = BuildQuestionDecision(d->toolInput, d->answers);
            }
        }
        if (decision.line.empty())
        {
            _answer(sessionId, decision.refusal); // nothing answered yet, or an answer past Claude Code's bounds: the dialog stays open
            return;
        }
        const int64_t sentMs = TeamsNowMs();
        // The first decision wins (the PC's own answer, or the Telegram bot's, may have come a moment before).
        const bool taken = asks && asks->Answer(askId, kAskConnectorTeams, decision.line);
        const std::wstring firstWhere = (!taken && asks) ? AskAnsweredWhere(asks->AnsweredBy(askId), kAskConnectorTeams) : std::wstring{};
        {
            std::lock_guard lk{ _mtx };
            if (QuestionDialog* d = _findDialogLocked(key))
            {
                if (taken)
                {
                    d->sentMs = sentMs;
                    d->cancelled = cancel;
                    _closeQuestionDialogLocked(*d, QuestionDialog::Phase::Sent, sentMs);
                }
                else
                {
                    d->elsewhere = firstWhere;
                    _closeQuestionDialogLocked(*d, QuestionDialog::Phase::Ended, sentMs);
                }
            }
        }
        // Sizes and counts only: the answers are the owner's words and stay out of the log.
        const std::wstring what = cancel ? std::wstring{ L"cancel" } :
                                           std::to_wstring(answered) + L" of " + std::to_wstring(count) + L" question(s) answered, " + std::to_wstring(decision.line.size()) + L" bytes";
        _log(L"[teams] " + ShortId(sessionId) + L" question " + std::to_wstring(askId) + L": " + (taken ? L"decision handed to the hook (" : L"TOO LATE (") + what + L")" +
             (taken || firstWhere.empty() ? std::wstring{} : L": it was answered " + firstWhere + L" first"));
        LogNav(L"remote teams question " + ShortId(sessionId) + L" -> " + (cancel ? L"cancelled" : L"answered") + (taken ? L"" : L" (too late)"));
        if (!taken)
        {
            _answer(sessionId, QuestionTooLateHtml(firstWhere));
        }
        else if (cancel)
        {
            _answer(sessionId, QuestionCancelledHtml());
        }
        // An answer that was taken needs no line of its own: the mirror's answer line shows what Claude got, and where from.
    }

    QuestionShow TeamsService::_questionForMirror(const std::wstring& sessionId, const Msg::TopicItem& it) noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                for (QuestionDialog& d : _dialogs)
                {
                    if (d.sessionId != sessionId || d.signature != it.text)
                    {
                        continue;
                    }
                    if (!d.toolUseId.empty())
                    {
                        if (d.toolUseId == it.toolUseId)
                        {
                            return QuestionShow::Taken; // the dialog knows its call already (the item was met twice)
                        }
                        continue; // a dialog of an earlier call with the same questions
                    }
                    // A dialog without its call yet takes the item when their times fit: Claude Code writes the question's
                    // line, then starts the hook, whose request comes a moment later — never before the line, and not long
                    // after it. (An ended dialog takes its item too: its replies are in the thread, and the mirror must not
                    // post the question a second time.)
                    const bool timesFit = it.tsMs <= 0 || (d.openedMs >= it.tsMs - 5'000 && d.openedMs - it.tsMs <= 120'000);
                    if (!timesFit)
                    {
                        continue;
                    }
                    d.toolUseId = it.toolUseId;
                    return QuestionShow::Taken;
                }
            }
            // No dialog shows it (yet). While this connector can take a question of the session, its request may still
            // come: the mirror waits for it. Else nothing here answers it: the mirror posts it, to be answered at the PC.
            return _acceptsAsk(sessionId) ? QuestionShow::Wait : QuestionShow::Post;
        }
        catch (...)
        {
            // Rule #18. Recovery: the question is shown by the mirror, to be answered at the PC.
            LogSwallowedException(L"TeamsService::_questionForMirror");
            return QuestionShow::Post;
        }
    }

    std::wstring TeamsService::_questionResultForMirror(const std::wstring& sessionId, const Msg::TopicItem& it) noexcept
    {
        try
        {
            if (it.toolUseId.empty())
            {
                return {};
            }
            // 1. Is the result a dialog's? (Every tool result of the session comes here: most are no dialog's.)
            std::shared_ptr<AskRegistry> asks;
            uint64_t askId = 0;
            std::wstring key;
            {
                std::lock_guard lk{ _mtx };
                for (const QuestionDialog& d : _dialogs)
                {
                    if (d.sessionId == sessionId && d.toolUseId == it.toolUseId)
                    {
                        askId = d.askId;
                        key = d.key;
                        break;
                    }
                }
                if (key.empty())
                {
                    return {};
                }
                asks = _asks;
            }
            // 2. Whose decision did the request take? Asked now, outside the lock: the other connector may have answered a
            // moment ago, before the tick's questions pass read it. "" = no connector did (the PC answered), or the
            // request is done with here (the dialog then knows already).
            const std::wstring answeredBy = asks ? asks->AnsweredBy(askId) : std::wstring{};
            const bool isAnswer = it.kind == Msg::TopicItemKind::Answer;
            uint64_t releaseId = 0;
            std::wstring note;
            {
                std::lock_guard lk{ _mtx };
                QuestionDialog* d = _findDialogLocked(key);
                if (!d)
                {
                    return {};
                }
                if (d->phase != QuestionDialog::Phase::Ended)
                {
                    if (answeredBy == kAskConnectorTeams)
                    {
                        d->byTeams = true;
                        d->decisionMs = d->sentMs;
                    }
                    else if (!answeredBy.empty())
                    {
                        d->elsewhere = AskAnsweredWhere(answeredBy, kAskConnectorTeams);
                    }
                    else if (!d->registryDone)
                    {
                        // No connector decided: the dialog was answered or dismissed at the PC. Claude Code does NOT end the
                        // hook then (measured on 2.1.291): released here, it prints nothing and ends — else it would wait
                        // until its claude exits.
                        d->registryDone = true;
                        releaseId = askId;
                    }
                    _closeQuestionDialogLocked(*d, QuestionDialog::Phase::Ended, TeamsNowMs());
                }
                // Where the answer was given, for the answer's line. Not for a cancel (its result is an error, no answer),
                // and not when Claude Code's own idle timeout resolved the dialog: nobody answered then.
                if (isAnswer && it.afkTimeoutMs == 0)
                {
                    note = QuestionAnsweredNote(d->byTeams && !d->cancelled, d->elsewhere, d->decisionMs, it.tsMs);
                }
            }
            if (releaseId != 0 && asks)
            {
                asks->Release(releaseId, isAnswer ? L"answered at the PC" : L"dismissed at the PC");
            }
            return note;
        }
        catch (...)
        {
            // Rule #18. Recovery: the answer's line says nothing about where; a hook that still waits ends with its claude.
            LogSwallowedException(L"TeamsService::_questionResultForMirror");
            return {};
        }
    }

    void TeamsService::_restartTeams(const std::wstring& sessionId)
    {
        if (!_hooks.restartSession)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        try
        {
            // KeepInterrupted: the transcript is not touched and the PC asks nothing (Telegram's answer for a restart with
            // nothing to ask). The hosting window, whichever it is, restarts its tab in place.
            _hooks.restartSession(sessionId, RestartTurnChoice::KeepInterrupted);
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_restartTeams");
            _answer(sessionId, L"The restart could not be asked for (hooks.log says why).");
            return;
        }
        LogNav(L"remote teams restart " + ShortId(sessionId) + L" -> asked the hosting window");
        _answer(sessionId, std::wstring{ kEmojiRestart } + L" <i>Restarting (the conversation goes on).</i>");
    }

    void TeamsService::_wakeTeams(const std::wstring& sessionId)
    {
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s || !s->live)
        {
            _answer(sessionId, L"This session is closed: resume it at the PC.");
            return;
        }
        if (s->started || s->external)
        {
            const bool ended = s->state == SessionState::Error || s->state == SessionState::Done;
            _answer(sessionId, ended ? L"<i>Its claude is not parked but ended: react " + std::wstring{ kEmojiRestart } + L" on the card to restart it.</i>" :
                                       std::wstring{ L"<i>The session is not parked.</i>" });
            return;
        }
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        try
        {
            _hooks.sessionAction(sessionId, L"start", L"", nullptr);
        }
        catch (...)
        {
            LogSwallowedException(L"TeamsService::_wakeTeams");
            _answer(sessionId, L"The tab could not be started (hooks.log says why).");
            return;
        }
        LogNav(L"remote teams wake " + ShortId(sessionId) + L" -> asked the hosting window");
        _answer(sessionId, std::wstring{ kEmojiWake } + L" <i>Starting the tab.</i>");
    }

    void TeamsService::_screenTeams(const std::wstring& sessionId)
    {
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        std::wstring title;
        if (const auto s = _registry->GetWithoutQueue(sessionId))
        {
            title = s->title;
        }
        const std::weak_ptr<TeamsService> self = weak_from_this();
        const auto once = std::make_shared<AnswerOnce>([self, sessionId]() {
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, L"<i>No window hosts this session's tab: there is no screen to send.</i>");
            }
        });
        LogNav(L"remote teams screen " + ShortId(sessionId) + L" -> asked the hosting window");
        // The STYLED snapshot (Telegram's 🖼 Screen Image): the window answers on its UI thread; the picture is drawn on a worker,
        // never there (Direct2D + WIC take tens of milliseconds for a full screen).
        _hooks.sessionAction(sessionId, L"screen-snapshot", L"", [self, sessionId, title, once](std::wstring snapshot) {
            if (!once->Claim())
            {
                return;
            }
            try
            {
                std::thread([self, sessionId, title, text = std::move(snapshot)]() noexcept {
                    const auto me = self.lock();
                    if (!me)
                    {
                        return; // the service is gone (an app quit)
                    }
                    try
                    {
                        const auto parsed = ParseScreenSnapshot(text);
                        if (!parsed)
                        {
                            // Not a snapshot this build reads: the screen's words, at least.
                            me->_answer(sessionId, ScreenTextPostHtml(text));
                            return;
                        }
                        const ScreenImage image = RenderScreenSnapshotPng(*parsed);
                        if (image.png.empty())
                        {
                            me->_answer(sessionId, L"The screen could not be drawn: " + Msg::TgEscapeHtml(image.error));
                            me->_log(L"[teams] screen picture of " + ShortId(sessionId) + L" failed: " + image.error);
                            return;
                        }
                        const int64_t now = TeamsNowMs();
                        const std::wstring caption = L"\U0001F5BC <b>" + Msg::TgEscapeHtml(title.empty() ? ShortId(sessionId) : Msg::TgOneLineTitle(title)) + L"</b> · " +
                                                     Msg::TgClockText(now, now) + L" · " + std::to_wstring(parsed->cols) + L"×" + std::to_wstring(parsed->rows);
                        me->_postImage(sessionId, caption, image.png);
                        me->_log(L"[teams] screen picture of " + ShortId(sessionId) + L": " + std::to_wstring(image.png.size() / 1024) + L" KB");
                    }
                    catch (...)
                    {
                        // Rule #18: an exception escaping a std::thread would end the process. Recovery: no picture this time.
                        LogSwallowedException(L"TeamsService::_screenTeams (worker)");
                    }
                }).detach();
            }
            catch (...)
            {
                // The worker could not start (std::system_error): the owner is told, nothing is drawing.
                LogSwallowedException(L"TeamsService::_screenTeams (thread)");
                if (const auto me = self.lock())
                {
                    me->_answer(sessionId, L"The screen could not be drawn (hooks.log says why).");
                }
            }
        });
    }

    void TeamsService::_postImage(const std::wstring& sessionId, const std::wstring& captionHtml, const std::string& png, AlertKind alert, OutboxPriority priority)
    {
        if (png.size() > kImagePostMaxBytes)
        {
            _answer(sessionId, captionHtml + L"<br><i>The picture is too large for one post (" + std::to_wstring(png.size() / 1024) + L" KB).</i>");
            return;
        }
        TeamsConfig config;
        Owner owner;
        std::wstring rootId;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _state.threads.find(sessionId);
            if (it == _state.threads.end())
            {
                return;
            }
            rootId = it->second.rootId;
            config = _config;
            owner = _owner;
            if (alert != AlertKind::None)
            {
                // D-C14: an alert is a trigger of the poll's pace, and its thread is active — as for a reply of words
                // (_postReply): the owner is likely to answer soon, and likely here.
                const int64_t now = TeamsNowMs();
                _lastAlertMs = now;
                _threadActiveMs[rootId] = now;
            }
        }
        _rememberOwnPost(rootId, captionHtml); // the caption's words: the poll knows the post as Agentmaster's before its answer
        OutboxItem item;
        item.priority = priority;
        item.op = GraphOp::Post;
        item.method = L"POST";
        item.path = RepliesPath(config.teamId, config.channelId, rootId);
        item.rootId = rootId;
        item.body = BuildImagePostJson(captionHtml, png, alert, owner);
        item.what = L"picture in " + sessionId.substr(0, 8);
        item.lane = sessionId;
        item.done = [this, rootId](const GraphResult& r) { _journalPost(r, rootId); };
        _enqueue(std::move(item));
    }

    void TeamsService::_statusTeams(const std::wstring& sessionId)
    {
        std::optional<SessionInfo> session = _registry->Get(sessionId);
        if (!session)
        {
            _answer(sessionId, L"This session is closed.");
            return;
        }
        if (session->kind != AgentKind::Claude)
        {
            _answer(sessionId, L"\U0001F4CA Claude Code's status, account and plan usage are read for Claude Code sessions; this one runs Codex.");
            return;
        }
        // One process-wide slot per report (the Telegram bot's too): two reports at once would run two hidden claudes for nothing.
        if (!SharedClaudeStatusProbe().TryBeginReport())
        {
            _answer(sessionId, L"Two status reports are being read right now; ask again in a moment.");
            return;
        }
        // The engine's claude.exe: the one every session runs, so the account and the usage are those sessions' own.
        const std::wstring claudeExe = _hooks.claudeExe ? _hooks.claudeExe() : std::wstring{};
        // Telegram's title TOKEN is its send layer's; here the title is plain escaped text.
        const std::wstring titleToken = Msg::TgEscapeHtml(Msg::TgOneLineTitle(session->title));
        LogNav(L"remote teams status " + ShortId(sessionId) + L" -> reading");
        try
        {
            std::thread([self = weak_from_this(), report = std::move(session), sessionId, titleToken, claudeExe]() noexcept {
                // The slot goes back on every path out of the worker, the service gone included.
                struct SlotRelease
                {
                    ~SlotRelease()
                    {
                        SharedClaudeStatusProbe().EndReport();
                    }
                } release;
                const auto me = self.lock();
                if (!me)
                {
                    return;
                }
                try
                {
                    Msg::ClaudeStatusReportInput in;
                    in.session = &*report;
                    in.titleToken = titleToken;
                    in.account = SharedClaudeStatusProbe().Account(claudeExe);
                    // The heartbeat, trusted only when it names THIS conversation (a pid Windows gave to another claude never matches).
                    SessionPresenceRow row;
                    if (report->pid != 0 && ReadSessionPresenceForPid(report->pid, row) && row.sessionId == report->id)
                    {
                        in.process.running = true;
                        in.process.pid = row.pid;
                        in.process.version = row.version;
                        in.process.status = row.status;
                        in.process.waitingFor = row.waitingFor;
                        in.process.startedAtMs = row.startedAtMs;
                    }
                    // The session's own transcript, or a message-less fork's source (every view of a conversation reads it so).
                    const ClaudeDisplayTranscript display = ResolveClaudeDisplayTranscript(report->id, report->forkParentId);
                    if (display.path.empty())
                    {
                        in.transcriptNote = L"No transcript yet: the session has no message, so the rows its transcript gives are not shown.";
                    }
                    else
                    {
                        std::wstring error;
                        if (ReadClaudeTranscriptStatusFile(display.path, in.transcript, error))
                        {
                            in.transcriptRead = true;
                            if (!display.forkSourceId.empty())
                            {
                                in.transcriptNote = L"A fork with no message of its own yet: the rows from its transcript are its source's (" + ShortId(display.forkSourceId) + L").";
                            }
                        }
                        else
                        {
                            in.transcriptNote = L"Its transcript could not be read: " + error;
                        }
                    }
                    // The plan usage last: the slowest read (~6 s, a hidden claude -p /usage), bounded by its own time limit.
                    in.usage = SharedClaudeStatusProbe().Usage(claudeExe);
                    in.nowMs = TeamsNowMs();
                    const std::vector<std::wstring> messages = Msg::BuildClaudeStatusReport(in);
                    for (const std::wstring& message : messages)
                    {
                        me->_answer(sessionId, TeamsHtmlFromTelegramHtml(message));
                    }
                    me->_log(L"[teams] status report of " + ShortId(sessionId) + L": " + std::to_wstring(messages.size()) + L" post(s)");
                }
                catch (...)
                {
                    // Rule #18: an exception escaping a std::thread would end the process. Recovery: one line in the thread.
                    LogSwallowedException(L"TeamsService::_statusTeams (worker)");
                    try
                    {
                        me->_answer(sessionId, L"The status could not be read (hooks.log says why).");
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"TeamsService::_statusTeams (worker answer)");
                    }
                }
            }).detach();
        }
        catch (...)
        {
            // The worker could not start: nothing reads, so the slot goes back, and the owner is told.
            LogSwallowedException(L"TeamsService::_statusTeams");
            SharedClaudeStatusProbe().EndReport();
            _answer(sessionId, L"The status could not be read (hooks.log says why).");
        }
    }

    void TeamsService::_unqueueTeams(const std::wstring& sessionId, const std::wstring& promptId)
    {
        bool removed = false;
        _registry->Update(sessionId, [&](SessionInfo& ss) {
            const auto it = std::find_if(ss.queue.begin(), ss.queue.end(), [&promptId](const QueuedPrompt& q) { return q.id == promptId && q.status == PromptStatus::Pending; });
            if (it != ss.queue.end())
            {
                ss.queue.erase(it);
                removed = true;
            }
        });
        LogNav(L"remote teams unqueue " + ShortId(sessionId) + (removed ? L" -> removed" : L" -> not waiting"));
        _answer(sessionId, removed ? std::wstring{ L"<i>Taken out of the queue.</i>" } : std::wstring{ L"<i>It was sent already (or is no longer queued).</i>" });
    }

    // ===== a reply that waits in the queue (§15.9) ===========================================================================

    bool TeamsService::_waitingReplyGone(const Watched& w)
    {
        bool removed = false;
        _registry->Update(w.sessionId, [&](SessionInfo& ss) { removed = TakeWaitingPrompt(ss.queue, w.payload).has_value(); });
        if (removed)
        {
            _answer(w.sessionId, WaitingReplyDeletedHtml());
        }
        LogNav(L"remote teams queued " + ShortId(w.sessionId) + (removed ? L" -> its reply was deleted: out of the queue" : L" -> its reply was deleted (the prompt no longer waits)"));
        return removed;
    }

    bool TeamsService::_waitingReplyLook(const Watched& w, const InboundMessage& reply)
    {
        if (reply.editedMs <= 0)
        {
            return false; // never edited: nothing to read again (the common case, and no registry read for it)
        }
        // The prompt as it waits now (a FULL read: the queue).
        std::wstring waitingText;
        {
            const auto s = _registry->Get(w.sessionId);
            if (!s)
            {
                return false;
            }
            const auto it = std::find_if(s->queue.begin(), s->queue.end(), [&w](const QueuedPrompt& q) { return q.id == w.payload && q.status == PromptStatus::Pending; });
            if (it == s->queue.end())
            {
                return false; // sent already (the watch ends at the follows' next step), or gone
            }
            waitingText = it->text;
        }
        const WaitingReplyDecision decision = DecideWaitingReply(waitingText, reply);
        if (decision.verdict == WaitingReplyVerdict::Replace)
        {
            // §15.6: new words from Teams reach a session's queue here too, so the mode is asked as _queueTeamsPrompt asks it.
            bool wordsAllowed = false;
            {
                std::lock_guard lk{ _mtx };
                wordsAllowed = _config.inbound == InboundMode::All;
            }
            if (!wordsAllowed)
            {
                return false; // the prompt keeps the words it was queued with
            }
            bool replaced = false;
            _registry->Update(w.sessionId, [&](SessionInfo& ss) { replaced = ReplaceWaitingPromptText(ss.queue, w.payload, decision.text); });
            if (replaced)
            {
                {
                    std::lock_guard lk{ _mtx };
                    // The mirror knows the new words as the owner's own when their echo comes (no second "You" line).
                    _teamsPrompts[w.sessionId].emplace_back(NormalizePromptTextForCompare(decision.text), TeamsNowMs());
                    _waitingRefusedMs.erase(w.messageId);
                }
                _answer(w.sessionId, WaitingReplyEditedHtml());
                LogNav(L"remote teams queued " + ShortId(w.sessionId) + L" -> its reply was edited: the prompt has the new words (chars=" + std::to_wstring(decision.text.size()) + L")");
            }
            return replaced;
        }
        if (decision.verdict == WaitingReplyVerdict::Refuse)
        {
            // Told once per edit: the reply is read again at every change of its thread, and before the send.
            bool tell = false;
            {
                std::lock_guard lk{ _mtx };
                int64_t& told = _waitingRefusedMs[w.messageId];
                tell = told < reply.editedMs;
                told = (std::max)(told, reply.editedMs);
            }
            if (tell)
            {
                _answer(w.sessionId, decision.refusalHtml);
                LogNav(L"remote teams queued " + ShortId(w.sessionId) + L" -> its reply was edited into a command: refused, the prompt keeps its words");
            }
        }
        return false;
    }

    void TeamsService::_moveFirstTeams(const Watched& w, const std::wstring& emoji)
    {
        _react(w.rootId, w.messageId, emoji, false); // consumed; the reply stays watched: its prompt still waits
        bool moved = false;
        _registry->Update(w.sessionId, [&](SessionInfo& ss) { moved = MoveWaitingPromptFirst(ss.queue, w.payload); });
        _answer(w.sessionId, MovedFirstHtml(moved));
        LogNav(L"remote teams movefirst " + ShortId(w.sessionId) + (moved ? L" -> first in the queue" : L" -> not waiting"));
        if (moved && _scheduler)
        {
            _scheduler->RequestAdvance(w.sessionId);
        }
    }

    void TeamsService::_sendNowTeams(const Watched& w, const std::wstring& emoji)
    {
        _react(w.rootId, w.messageId, emoji, false); // consumed
        // What /steer itself would refuse is refused BEFORE the words leave their prompt, so a refusal loses nothing: the
        // mode (§15.6), and a session that is closed or that the registry no longer knows.
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            _answer(w.sessionId, InboundOffReplyHtml());
            return;
        }
        const auto s = _registry->GetWithoutQueue(w.sessionId);
        if (!s || !s->live)
        {
            _answer(w.sessionId, TeamsHtmlFromTelegramHtml(Msg::SteerReplyHtml(Msg::SteerAction::Closed)));
            return;
        }
        std::optional<std::wstring> words;
        _registry->Update(w.sessionId, [&](SessionInfo& ss) { words = TakeWaitingPrompt(ss.queue, w.payload); });
        if (!words)
        {
            _answer(w.sessionId, L"<i>It was sent already (or is no longer queued).</i>");
            LogNav(L"remote teams sendnow " + ShortId(w.sessionId) + L" -> not waiting");
            return;
        }
        {
            // The words left their prompt: the reply's watch ends (the steer below follows the reply under a new prompt).
            std::lock_guard lk{ _mtx };
            _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }), _state.watched.end());
            _stateDirty = true;
            _waitingRefusedMs.erase(w.messageId);
            _preSendAliveMs.erase(w.messageId);
        }
        LogNav(L"remote teams sendnow " + ShortId(w.sessionId) + L" -> its words go by /steer's path");
        // Sent now, into a running turn too; or first in the queue when the session cannot take words now (its answer says which).
        _steerTeams(w.sessionId, w.rootId, w.messageId, *words);
    }

    bool TeamsService::_preSendCheck(const std::wstring& sessionId, const QueuedPrompt& prompt) noexcept
    {
        try
        {
            if (prompt.remoteSource.rfind(kTeamsSourcePrefix, 0) != 0)
            {
                return true; // not a prompt of this connector
            }
            std::shared_ptr<GraphClient> http;
            TeamsConfig config;
            std::optional<Watched> watch;
            const int64_t now = TeamsNowMs();
            {
                std::lock_guard lk{ _mtx };
                if (_stopping)
                {
                    return true;
                }
                http = _http;
                config = _config;
                // Only a REPLY is looked at: its watch names the thread's root. The words of a new post are the post
                // itself, which is the session's card by now and has no watch.
                const auto it = std::find_if(_state.watched.begin(), _state.watched.end(),
                                             [&prompt](const Watched& x) { return x.kind == MessageKind::QueuedPrompt && x.payload == prompt.id; });
                if (it == _state.watched.end())
                {
                    return true;
                }
                watch = *it;
                if (const auto alive = _preSendAliveMs.find(watch->messageId); alive != _preSendAliveMs.end() && now - alive->second < kPreSendCheckReuseMs)
                {
                    return true; // found as it was queued a moment ago (a declined send tried again): no second read
                }
            }
            if (!http || watch->sessionId != sessionId || config.inbound == InboundMode::None)
            {
                return true; // nothing can be read (a mirror reads nothing): the prompt goes as planned
            }
            GraphResult r;
            if (!_readGet(*http, MessagePath(config.teamId, config.channelId, watch->rootId, watch->messageId), L"queued reply before its send", r, kPreSendCheckTimeoutMs))
            {
                return true; // no source can read now
            }
            InboundMessage reply;
            if (r.Ok())
            {
                reply = ParseInboundMessage(r.body);
            }
            else if (r.httpStatus == 404)
            {
                reply.deleted = true; // gone for good: the same as a deleted reply
            }
            else
            {
                return true; // no answer, or a refusal: the reply's state is not known, and a lost prompt costs more than a stray one
            }
            if (reply.deleted)
            {
                {
                    std::lock_guard lk{ _mtx };
                    _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&watch](const Watched& x) { return x.messageId == watch->messageId; }),
                                         _state.watched.end());
                    _stateDirty = true;
                    _waitingRefusedMs.erase(watch->messageId);
                    _preSendAliveMs.erase(watch->messageId);
                }
                return !_waitingReplyGone(*watch); // out of the queue: the plan is decided again
            }
            if (_waitingReplyLook(*watch, reply))
            {
                return false; // the prompt has new words: the plan is decided again, and the send takes them
            }
            std::lock_guard lk{ _mtx };
            _preSendAliveMs[watch->messageId] = now;
            for (auto it = _preSendAliveMs.begin(); it != _preSendAliveMs.end();)
            {
                it = now - it->second >= kPreSendCheckReuseMs ? _preSendAliveMs.erase(it) : std::next(it); // bounded: only fresh answers stay
            }
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the prompt goes as planned (the check could not tell).
            LogSwallowedException(L"TeamsService::_preSendCheck");
            return true;
        }
    }

    void TeamsService::_queueTeams(const std::wstring& sessionId)
    {
        const auto s = _registry->Get(sessionId); // a FULL read: the queue is listed
        if (!s)
        {
            _answer(sessionId, L"This session is not known any more.");
            return;
        }
        _answer(sessionId, QueueListHtml(*s));
        LogNav(L"remote teams /queue " + ShortId(sessionId) + L" -> listed");
    }

    // ===== the conversation hold (§15.12; OBSERVER.md §22) ===================================================================
    //
    // The gate and the connector meet only through the gate's two files (ConversationHold.h): the tick READS the HELD files
    // and posts one notice per waiting gate; the owner's ▶️ WRITES the GO file that names the waiting gate. No window is
    // asked, so the notice and the start work whichever window hosts the tab, and while that window's UI thread is busy.

    void TeamsService::_convHoldStep(int64_t nowMs) noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                if (nowMs - _lastConvHoldStepMs < kConvHoldStepGapMs)
                {
                    return;
                }
                _lastConvHoldStepMs = nowMs;
            }
            // 1. The gates that wait now. File reads: outside the lock.
            std::vector<std::pair<std::wstring, uint32_t>> stale;
            const std::vector<WaitingGate> gates = ReadWaitingGates(_profileDir, stale);
            for (const auto& gone : stale)
            {
                _log(L"[teams] " + ShortId(gone.first) + L" conversation hold: a stale HELD file removed (its gate process " + std::to_wstring(gone.second) + L" ended)");
            }
            std::map<std::wstring, uint32_t> waiting;
            for (const WaitingGate& gate : gates)
            {
                waiting[gate.sessionId] = gate.file.gatePid;
            }
            // 2. What is due (PlanHoldNotices), and the run's memory brought up to date — under the lock.
            HoldNoticePlan plan;
            {
                std::lock_guard lk{ _mtx };
                const bool anyWatch = std::any_of(_state.watched.begin(), _state.watched.end(), [](const Watched& w) { return w.kind == MessageKind::Hold; });
                if (waiting.empty() && _holdNoticed.empty() && !anyWatch)
                {
                    return; // the usual pass: nothing waits, and nothing was told
                }
                std::set<std::wstring> withThread;
                for (const auto& entry : waiting)
                {
                    const auto thread = _state.threads.find(entry.first);
                    if (thread != _state.threads.end() && !thread->second.rootId.empty())
                    {
                        withThread.insert(entry.first);
                    }
                }
                plan = PlanHoldNotices(waiting, _state.watched, _holdNoticed, withThread, nowMs);
                // A hold that ended is forgotten first: a NEW hold of the same conversation (another gate) is in `post` too.
                for (const std::wstring& sessionId : plan.forget)
                {
                    _holdNoticed.erase(sessionId);
                }
                if (!plan.endWatches.empty())
                {
                    _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(),
                                                        [&plan](const Watched& w) {
                                                            return w.kind == MessageKind::Hold &&
                                                                   std::find(plan.endWatches.begin(), plan.endWatches.end(), w.messageId) != plan.endWatches.end();
                                                        }),
                                         _state.watched.end());
                    _stateDirty = true;
                }
                // Remembered BEFORE the post is queued: the next pass must not queue the same notice while its answer is
                // on its way.
                for (const std::wstring& sessionId : plan.post)
                {
                    _holdNoticed[sessionId] = HoldNoticed{ waiting[sessionId], 0 };
                }
            }
            for (const std::wstring& ended : plan.endWatches)
            {
                _log(L"[teams] conversation hold: the notice " + ended + L" is watched no longer (its hold ended)");
            }
            // 3. The notices. Silent, in the session's lane (in order with the mirror's posts of the same thread).
            for (const std::wstring& sessionId : plan.post)
            {
                const auto gate = std::find_if(gates.begin(), gates.end(), [&sessionId](const WaitingGate& g) { return g.sessionId == sessionId; });
                if (gate == gates.end())
                {
                    continue;
                }
                const uint32_t gatePid = gate->file.gatePid;
                _postReply(sessionId, HoldNoticeHtml(gate->file), AlertKind::None, OutboxPriority::Mirror, 0,
                           [this, sessionId, gatePid](const GraphResult& r) { _onHoldNoticePosted(r, sessionId, gatePid); });
                _log(L"[teams] " + ShortId(sessionId) + L" conversation hold: notice queued (its tab waits; a live claude, pid " + std::to_wstring(gate->file.holderPid) +
                     L", runs the conversation; gate process " + std::to_wstring(gatePid) + L")");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: no notice in this pass; the next one reads the folder again. A notice that was queued is
            // never repeated: _holdNoticed keeps what it recorded before the throw.
            LogSwallowedException(L"TeamsService::_convHoldStep");
        }
    }

    void TeamsService::_onHoldNoticePosted(const GraphResult& r, const std::wstring& sessionId, uint32_t gatePid) noexcept
    {
        try
        {
            const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
            std::lock_guard lk{ _mtx };
            if (id.empty())
            {
                // Not posted. Asked again after a minute, and only while this gate still waits: a refusal that would come
                // again (a thread that is gone) must not be asked at every pass.
                const auto told = _holdNoticed.find(sessionId);
                if (told != _holdNoticed.end() && told->second.gatePid == gatePid)
                {
                    told->second.retryAtMs = TeamsNowMs() + kHoldNoticeRetryMs;
                }
                return;
            }
            const auto thread = _state.threads.find(sessionId);
            if (thread == _state.threads.end())
            {
                return;
            }
            // Watched from here on, with no end of its own: the hold's step ends the watch when the hold ends.
            Watched w;
            w.messageId = id;
            w.rootId = thread->second.rootId;
            w.kind = MessageKind::Hold;
            w.sessionId = sessionId;
            w.payload = HoldWatchPayload(gatePid);
            w.expiresMs = 0;
            _state.watched.push_back(std::move(w));
            _stateDirty = true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the notice is posted but not watched, so its emoji does nothing; the tab starts by itself
            // when the other claude ends, or at the PC.
            LogSwallowedException(L"TeamsService::_onHoldNoticePosted");
        }
    }

    void TeamsService::_startHeldTeams(const Watched& w, const std::wstring& emoji)
    {
        Msg::HoldStartAnywayResult result = Msg::HoldStartAnywayResult::NotWaiting;
        uint32_t startedGate = 0;
        if (IsConversationHoldId(w.sessionId))
        {
            // The HELD file is read AT the press: a gate that started already, or whose tab was closed, must not be
            // "started" again — a GO file names ONE gate process, and only the live gate this notice was made for gets one.
            const std::optional<ConversationHoldFile> file = ReadHeldFile(ConversationHoldHeldPathIn(_profileDir, w.sessionId));
            if (file && file->gatePid == HoldGatePidFromPayload(w.payload) && ProcessAlive(file->gatePid))
            {
                if (WriteGoFile(ConversationHoldGoPathIn(_profileDir, w.sessionId), ConversationHoldGoFileText(file->gatePid)))
                {
                    result = Msg::HoldStartAnywayResult::Started;
                    startedGate = file->gatePid;
                }
                else
                {
                    const DWORD lastError = ::GetLastError();
                    result = Msg::HoldStartAnywayResult::Failed;
                    _log(L"[teams] " + ShortId(w.sessionId) + L" conversation hold: the start could not write the GO file (Windows error " + std::to_wstring(lastError) + L")");
                }
            }
        }
        _react(w.rootId, w.messageId, emoji, false); // consumed, whatever came of it
        if (result != Msg::HoldStartAnywayResult::Failed)
        {
            // Started, or nothing waits for this notice any more: it has nothing left to start. A failed write keeps the
            // watch — the owner sets the emoji again.
            std::lock_guard lk{ _mtx };
            _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }),
                                 _state.watched.end());
            _stateDirty = true;
            if (startedGate != 0)
            {
                // The gate reads the GO file within a quarter second, then starts claude and removes its HELD file. Until
                // then the file still says "waiting", and this notice's watch is gone: the gate is remembered as told, so
                // the tick's look in between posts no second notice for it (the look forgets it when the file is gone).
                _holdNoticed[w.sessionId] = HoldNoticed{ startedGate, 0 };
            }
        }
        LogNav(L"remote teams start-anyway " + ShortId(w.sessionId) + L" -> " +
               (result == Msg::HoldStartAnywayResult::Started ? L"started (gate process " + std::to_wstring(startedGate) + L")" :
                result == Msg::HoldStartAnywayResult::NotWaiting ? std::wstring{ L"not waiting" } :
                                                                   std::wstring{ L"failed" }));
        _answer(w.sessionId, HoldStartAnswerHtml(result));
    }

    // ===== the automatic restart's two emoji (§15.12; HOOKS.md "the automatic restart") ======================================

    void TeamsService::_autoRestartTeams(const std::wstring& sessionId, bool now)
    {
        // A static literal: the lambdas below capture the pointer, never a view into a temporary.
        const wchar_t* const verbWord = now ? L"auto-restart-now" : L"auto-restart-stop";
        const auto s = _registry->GetWithoutQueue(sessionId); // the lean read: nothing here needs the queue
        if (!s || !s->live)
        {
            LogNav(L"remote teams " + std::wstring{ verbWord } + L" " + ShortId(sessionId) + L" -> closed");
            _answer(sessionId, L"This session is closed.");
            return;
        }
        // A card that is a moment behind (the restart ran, healed or was stopped since it was drawn): the record has no plan
        // any more, so the answer is given here — the window would say the same, after a round trip.
        if (!Msg::SessionHasAutoRestartPlan(*s))
        {
            LogNav(L"remote teams " + std::wstring{ verbWord } + L" " + ShortId(sessionId) + L" -> nothing-planned (the record has no plan)");
            _answer(sessionId, AutoRestartAnswerHtml(Msg::AutoRestartControlResult::NothingPlanned));
            return;
        }
        if (!_hooks.sessionAction)
        {
            _answer(sessionId, L"Not available here."); // a host without the window round trip (the m5 harness): the plan lives in a window
            return;
        }
        const std::weak_ptr<TeamsService> self = weak_from_this();
        // No window answered (none hosts the tab): the owner is told, and nothing is claimed.
        const auto once = std::make_shared<AnswerOnce>([self, sessionId, verbWord]() {
            if (const auto me = self.lock())
            {
                me->_answer(sessionId, AutoRestartAnswerHtml(Msg::AutoRestartControlResult::Failed));
                LogNav(L"remote teams " + std::wstring{ verbWord } + L" " + ShortId(sessionId) + L" -> no-answer (no window hosts its tab)");
            }
        });
        LogNav(L"remote teams " + std::wstring{ verbWord } + L" " + ShortId(sessionId) + L" -> asked the hosting window");
        _hooks.sessionAction(sessionId, std::wstring{ now ? Msg::kAutoRestartNowAction : Msg::kAutoRestartStopAction }, std::wstring{},
                             [self, sessionId, once, verbWord](std::wstring word) {
                                 // The hosting window's UI thread: the claim first, so the guard stays silent once a window answered.
                                 if (!once->Claim())
                                 {
                                     return;
                                 }
                                 if (const auto me = self.lock())
                                 {
                                     // The window's own word (an unknown one reads as Failed: nothing is claimed). The card
                                     // loses its plan line by itself once the window cleared the plan.
                                     const Msg::AutoRestartControlResult result = Msg::ParseAutoRestartControlResult(word);
                                     me->_answer(sessionId, AutoRestartAnswerHtml(result));
                                     LogNav(L"remote teams " + std::wstring{ verbWord } + L" " + ShortId(sessionId) + L" -> " +
                                            std::wstring{ Msg::AutoRestartControlResultWord(result) });
                                 }
                             });
    }

    // ===== /retitle (§15.12; AI_TITLES.md §12) ===============================================================================

    void TeamsService::_retitleTeams(const std::wstring& sessionId, const std::wstring& args)
    {
        const auto nav = [&sessionId](const std::wstring& outcome) { LogNav(L"remote teams /retitle " + ShortId(sessionId) + L" -> " + outcome); };
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s)
        {
            _answer(sessionId, L"This session is not known any more.");
            nav(L"refused:unknown");
            return;
        }
        if (s->kind != AgentKind::Claude)
        {
            // Refused here, not by the titler's worker: it is a fact of the record, and the owner hears it at once.
            _answer(sessionId, RetitleNotClaudeTeamsHtml());
            nav(L"refused:not-claude");
            return;
        }
        if (!_retitleAsk)
        {
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RetitleNotTakenHtml(false)));
            nav(L"refused:unavailable");
            return;
        }
        const std::wstring wish = AiTitle::NormalizeAiRetitleWish(args);
        // The outcome comes on the titler's worker thread. The service is held WEAKLY: an app quit may end it while the
        // model writes, and a callback that kept it alive would answer into a service that stopped.
        const std::weak_ptr<TeamsService> self = weak_from_this();
        const AiRetitleStart start = _retitleAsk(sessionId, wish, [self, sessionId](const AiRetitleOutcome& outcome) {
            if (const auto me = self.lock())
            {
                me->_retitleAnswered(sessionId, outcome);
            }
        });
        switch (start)
        {
        case AiRetitleStart::Queued:
            nav(wish.empty() ? std::wstring{ L"queued" } : L"queued with a wish (" + std::to_wstring(wish.size()) + L" chars)");
            return; // no answer now: the outcome says what the title is
        case AiRetitleStart::AlreadyRunning:
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RetitleBusyHtml()));
            nav(L"refused:already-running");
            return;
        case AiRetitleStart::QueueFull:
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RetitleNotTakenHtml(true)));
            nav(L"refused:queue-full");
            return;
        case AiRetitleStart::Unavailable:
        default:
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::RetitleNotTakenHtml(false)));
            nav(L"refused:unavailable");
            return;
        }
    }

    void TeamsService::_retitleAnswered(const std::wstring& sessionId, const AiRetitleOutcome& outcome) noexcept
    {
        try
        {
            if (outcome.renamed)
            {
                // The registry carries the new title: the card and the thread's name follow by the card's own step (the
                // title is a fact of the card). The answer names both titles where the owner asked.
                _answer(sessionId, RetitleDoneHtml(outcome.from, outcome.to));
                _log(L"[teams] " + ShortId(sessionId) + L" retitled from Teams in " + std::to_wstring(outcome.tookMs) + L" ms");
                LogNav(L"remote teams /retitle " + ShortId(sessionId) + L" -> renamed");
                return;
            }
            // The AI's refused answer is shown unless it only repeats the title the session has (the reason says that already).
            const bool showAnswer = !outcome.to.empty() && !AiTitle::AiTitlesSameName(outcome.to, outcome.from);
            _answer(sessionId, RetitleKeptTeamsHtml(outcome.why, showAnswer ? std::wstring_view{ outcome.to } : std::wstring_view{}));
            _log(L"[teams] " + ShortId(sessionId) + L" retitle from Teams kept the title: " + outcome.why);
            LogNav(L"remote teams /retitle " + ShortId(sessionId) + L" -> kept");
        }
        catch (...)
        {
            // Rule #18. Recovery: the owner gets no answer line; a rename that happened stands, and the card shows it.
            LogSwallowedException(L"TeamsService::_retitleAnswered");
        }
    }

    // ===== the session's note (§15.12; SESSION_NOTES.md) =====================================================================

    std::wstring TeamsService::_noteForCard(const std::wstring& sessionId) noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _mtx };
                if (const auto shown = _notesShown.find(sessionId); shown != _notesShown.end())
                {
                    return shown->second;
                }
            }
            // First sight: one record read, OUTSIDE the lock (the store takes its own cache lock and may read the file).
            std::wstring stored = GetSessionNoteIn(_sessionStoreDir, sessionId).text;
            std::lock_guard lk{ _mtx };
            // A write of this connector's (_noteTeams) may have filled it meanwhile: that value is the newer one, and stays.
            return _notesShown.try_emplace(sessionId, std::move(stored)).first->second;
        }
        catch (...)
        {
            // Rule #18. Recovery: this card is built without a note, and nothing is remembered — the next card asks again.
            LogSwallowedException(L"TeamsService::_noteForCard");
            return {};
        }
    }

    void TeamsService::_notesStep() noexcept
    {
        try
        {
            // The epoch is read BEFORE the look and recorded only AFTER it (SessionNotesEpoch's reader contract): a write
            // during the look moves the epoch past the recorded value, so the next tick looks again.
            const uint64_t epoch = SessionNotesEpoch();
            std::vector<std::wstring> sessions;
            {
                std::lock_guard lk{ _mtx };
                if (_notesEpochKnown && epoch == _notesEpochSeen)
                {
                    return; // no note was written in this process since the last look: nothing is read
                }
                sessions.reserve(_notesShown.size());
                for (const auto& entry : _notesShown)
                {
                    sessions.push_back(entry.first);
                }
            }
            for (const std::wstring& sessionId : sessions)
            {
                const std::wstring stored = GetSessionNoteIn(_sessionStoreDir, sessionId).text; // outside the lock
                std::lock_guard lk{ _mtx };
                const auto shown = _notesShown.find(sessionId);
                if (shown == _notesShown.end() || shown->second == stored)
                {
                    continue;
                }
                shown->second = stored;
                // §15.11: an input of the cards changed that is in no session's record — no card counts as settled until it
                // was looked at once more (the settled key holds this generation).
                ++_notesGen;
            }
            std::lock_guard lk{ _mtx };
            _notesEpochSeen = epoch;
            _notesEpochKnown = true;
        }
        catch (...)
        {
            // Rule #18. Recovery: this look stops here. The epoch was not recorded, so the next tick looks again; a session
            // already brought up to date reads "the same" then.
            LogSwallowedException(L"TeamsService::_notesStep");
        }
    }

    void TeamsService::_noteTeams(const std::wstring& sessionId, const std::wstring& args)
    {
        const auto nav = [&sessionId](const std::wstring& outcome) { LogNav(L"remote teams /note " + ShortId(sessionId) + L" -> " + outcome); };
        const Msg::NoteCommand command = Msg::ParseNoteCommandArgs(args);
        if (command.kind == Msg::NoteCommandKind::Usage)
        {
            _answer(sessionId, NoteUsageTeamsHtml());
            nav(L"usage");
            return;
        }
        bool written = false;
        bool cut = false;
        std::wstring normalized;
        try
        {
            // The note as the store holds it NOW, never the cards' copy: an edit made at the PC a moment ago counts.
            const StoredSessionNote stored = GetSessionNoteIn(_sessionStoreDir, sessionId);
            if (command.kind == Msg::NoteCommandKind::Show)
            {
                _answer(sessionId, NoteShowTeamsHtml(stored.text, stored.atUnixMs, TeamsNowMs()));
                nav(L"shown");
                return;
            }
            if (command.kind == Msg::NoteCommandKind::Remove && stored.text.empty())
            {
                _answer(sessionId, NoteNothingToRemoveTeamsHtml());
                nav(L"nothing to remove");
                return;
            }
            std::wstring raw; // Remove: it stays empty, and the store removes the note
            if (command.kind == Msg::NoteCommandKind::Set)
            {
                raw = command.text;
            }
            else if (command.kind == Msg::NoteCommandKind::Append)
            {
                raw = Msg::ComposeWindowNote(Msg::NoteWriteMode::Append, stored.text, command.text); // on a line of its own
            }
            normalized = NormalizeSessionNote(raw, &cut);
            written = SetSessionNoteIn(_sessionStoreDir, sessionId, normalized, TeamsNowMs());
        }
        catch (...)
        {
            // Rule #18. Recovery: read as a refused write (below) — nothing is claimed written.
            LogSwallowedException(L"TeamsService::_noteTeams");
            written = false;
        }
        if (!written)
        {
            // Nothing was written: a record that cannot be read is never replaced (Rule #16). The words are still in the
            // owner's reply.
            _answer(sessionId, Msg::TgEscapeHtml(std::wstring{ Msg::kNoteWriteFailedText }));
            _log(L"[teams] " + ShortId(sessionId) + L" note not written (/note): the session store refused it");
            nav(L"refused:store");
            return;
        }
        {
            // The card shows the new note at its next pass: the shown note is set here, and the shown notes' generation
            // moves, so the card's step runs again although the session's record did not change (the note is no part of it).
            std::lock_guard lk{ _mtx };
            _notesShown[sessionId] = normalized;
            ++_notesGen;
        }
        // Words that the store's rule leaves nothing of (control characters alone) removed the note: said as it is.
        _answer(sessionId, NoteWrittenTeamsHtml(normalized.empty() ? Msg::NoteCommandKind::Remove : command.kind, cut));
        // The size, never the text: a note is the owner's own words, and hooks.log is a diagnostic log.
        _log(L"[teams] " + ShortId(sessionId) + L" note " +
             (normalized.empty() ? std::wstring{ L"removed" } : L"written, " + std::to_wstring(normalized.size()) + L" chars" + (cut ? L", cut at the cap" : L"")) + L" (/note)");
        nav(command.kind == Msg::NoteCommandKind::Remove ? L"removed" : command.kind == Msg::NoteCommandKind::Append ? L"line added" : L"written");
    }

    // ===== /btw: a side question about the session (§15.12; MESSAGING.md §21.56) =============================================
    //
    // Nothing is typed into the session and nothing is written to its transcript: the question is asked in the session's own
    // claude through its link when that is live, else by a hidden fork (SideQuestion.h). The btw thread — the earlier
    // exchanges each new question carries — is one file per session under the profile, shared with the Telegram bot.

    void TeamsService::_btwTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const Msg::BtwMessage& m)
    {
        switch (m.verb)
        {
        case Msg::BtwVerb::Usage:
        {
            bool readable = true;
            const SideQuestionThread thread = _btw.loadThread ? _btw.loadThread(sessionId, readable) : SideQuestionThread{};
            _answer(sessionId, BtwUsageTeamsHtml(thread.exchanges.size()));
            LogNav(L"remote teams /btw " + ShortId(sessionId) + L" -> usage (" + std::to_wstring(thread.exchanges.size()) + L" in the thread)");
            return;
        }
        case Msg::BtwVerb::Clear:
        {
            const int forgotten = _btw.clearThread ? _btw.clearThread(sessionId) : -1;
            _answer(sessionId, TeamsHtmlFromTelegramHtml(Msg::BtwClearedHtml(forgotten)));
            _log(L"[teams] " + ShortId(sessionId) + L" btw thread cleared from Teams (" +
                 (forgotten < 0 ? std::wstring{ L"failed" } : std::to_wstring(forgotten) + L" exchange(s)") + L")");
            LogNav(L"remote teams /btw clear " + ShortId(sessionId) + L" -> " + (forgotten < 0 ? std::wstring{ L"failed" } : L"cleared " + std::to_wstring(forgotten)));
            return;
        }
        case Msg::BtwVerb::Ask:
            _askBtwTeams(sessionId, rootId, replyId, m.question, false);
            return;
        case Msg::BtwVerb::None:
        default:
            return;
        }
    }

    void TeamsService::_askBtwTeams(const std::wstring& sessionId, const std::wstring& rootId, const std::wstring& replyId, const std::wstring& question, bool confirmed)
    {
        const auto nav = [&sessionId, &question](const std::wstring& outcome) {
            LogNav(L"remote teams /btw " + ShortId(sessionId) + L" chars=" + std::to_wstring(question.size()) + L" -> " + outcome);
        };
        // §15.6: the last gate before these words of the owner's leave the connector. A confirm's ✅ comes here too, so a
        // mode that was switched to "actions" while the confirm waited holds the question it carries.
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            _answer(sessionId, InboundOffReplyHtml());
            nav(L"refused:teamsInbound");
            return;
        }
        const auto s = _registry->GetWithoutQueue(sessionId); // the lean read: the state, the kind and the activity stamps
        if (!s)
        {
            _answer(sessionId, L"This session is not known any more.");
            nav(L"refused:unknown");
            return;
        }
        if (s->kind != AgentKind::Claude)
        {
            _answer(sessionId, BtwNotClaudeTeamsHtml());
            nav(L"refused:not-claude");
            return;
        }
        const int64_t now = TeamsNowMs();
        if (!confirmed && !SideQuestionCacheLikelyWarm(*s, now))
        {
            // The cache most likely lapsed: the fork would pay for the whole conversation again. The owner is asked first;
            // the confirm's watch carries the question, so the ✅ needs no second read of the owner's reply.
            const int64_t last = (std::max)(s->convApiActivityUnixMs, s->lastTurnUnixMs);
            const std::wstring payload = BtwConfirmPayload(replyId, question);
            _postReply(sessionId, BtwColdCacheConfirmHtml(now - last, s->contextTokens), AlertKind::None, OutboxPriority::Answer, 0,
                       [this, sessionId, payload](const GraphResult& r) {
                           try
                           {
                               if (!r.Ok())
                               {
                                   return;
                               }
                               const std::wstring id = r.body.StrAt(L"id");
                               if (id.empty())
                               {
                                   return;
                               }
                               std::lock_guard lk{ _mtx };
                               const auto thread = _state.threads.find(sessionId);
                               if (thread == _state.threads.end())
                               {
                                   return;
                               }
                               Watched w;
                               w.messageId = id;
                               w.rootId = thread->second.rootId;
                               w.kind = MessageKind::Confirm;
                               w.sessionId = sessionId;
                               w.payload = payload;
                               w.expiresMs = TeamsNowMs() + kConfirmWindowMs;
                               _state.watched.push_back(std::move(w));
                               _stateDirty = true;
                           }
                           catch (...)
                           {
                               // Rule #18. Recovery: the question is posted but not watched: its ✅ does nothing; the owner asks again.
                               LogSwallowedException(L"TeamsService::_askBtwTeams (watch)");
                           }
                       });
            nav(L"asked:cold-cache");
            return;
        }
        bool full = false;
        {
            std::lock_guard lk{ _mtx };
            full = _btwQueue.size() >= kBtwMaxWaiting;
            if (!full)
            {
                BtwJob job;
                job.sessionId = sessionId;
                job.rootId = rootId;
                job.replyId = replyId;
                job.question = question;
                job.askedAtMs = now;
                _btwQueue.push_back(std::move(job));
            }
        }
        if (full)
        {
            _answer(sessionId, BtwTooManyTeamsHtml());
            nav(L"refused:too-many");
            return;
        }
        if (!replyId.empty())
        {
            _react(rootId, replyId, kEmojiSeen, true); // taken: the answer follows (the worker takes the emoji off again)
        }
        nav(confirmed ? L"queued (asked anyway)" : L"queued");
        _pumpBtw();
    }

    void TeamsService::_pumpBtw() noexcept
    {
        try
        {
            // The engine's claude.exe, read here (the hook is the service's own; the worker gets a copy).
            const std::wstring claudeExe = _hooks.claudeExe ? _hooks.claudeExe() : std::wstring{};
            for (;;)
            {
                BtwJob job;
                bool onCaller = false;
                {
                    std::lock_guard lk{ _mtx };
                    if (_btwRunning.size() >= kBtwMaxRunning)
                    {
                        return;
                    }
                    // The oldest question whose session runs none now (one per session keeps its btw thread in order).
                    const auto next = std::find_if(_btwQueue.begin(), _btwQueue.end(), [this](const BtwJob& waiting) { return _btwRunning.count(waiting.sessionId) == 0; });
                    if (next == _btwQueue.end())
                    {
                        return;
                    }
                    job = std::move(*next);
                    _btwQueue.erase(next);
                    _btwRunning.insert(job.sessionId);
                    onCaller = _btwOnCaller;
                }
                if (onCaller)
                {
                    // The harness: its stand-in answers at once, and a test has no thread to wait for.
                    _runBtw(job, claudeExe);
                    std::lock_guard lk{ _mtx };
                    _btwRunning.erase(job.sessionId);
                    continue;
                }
                try
                {
                    std::thread([self = weak_from_this(), job, claudeExe]() noexcept {
                        const auto me = self.lock();
                        if (!me)
                        {
                            return; // the service is gone (an app quit): nothing to answer to
                        }
                        me->_runBtw(job, claudeExe);
                        try
                        {
                            std::lock_guard lk{ me->_mtx };
                            me->_btwRunning.erase(job.sessionId);
                        }
                        catch (...)
                        {
                            // Rule #18. Recovery: the session's slot stays taken; its next /btw waits until a restart of the connector.
                            LogSwallowedException(L"TeamsService::_pumpBtw (the worker's slot)");
                        }
                        me->_pumpBtw();
                    }).detach();
                }
                catch (...)
                {
                    // The worker could not start (std::system_error): the question is answered with the failure, its slot freed.
                    LogSwallowedException(L"TeamsService::_pumpBtw (worker)");
                    {
                        std::lock_guard lk{ _mtx };
                        _btwRunning.erase(job.sessionId);
                    }
                    if (!job.replyId.empty())
                    {
                        _react(job.rootId, job.replyId, kEmojiSeen, false);
                    }
                    _answer(job.sessionId, BtwFailedTeamsHtml(L"its worker could not start (hooks.log says why)"));
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the questions still waiting go at the next pump (the next question asked, or another one's end).
            LogSwallowedException(L"TeamsService::_pumpBtw");
        }
    }

    void TeamsService::_runBtw(const BtwJob& job, const std::wstring& claudeExe) noexcept
    {
        // The owner's reply loses its "seen" emoji on every way out: the answer, or why there is none, follows it.
        const auto seenOff = [this, &job]() {
            if (!job.replyId.empty())
            {
                _react(job.rootId, job.replyId, kEmojiSeen, false);
            }
        };
        try
        {
            const auto s = _registry->Get(job.sessionId);
            if (!s)
            {
                seenOff();
                _answer(job.sessionId, BtwFailedTeamsHtml(L"the session is gone"));
                return;
            }
            // The conversation to fork: the session's own, or a message-less fork's source; none = nothing to ask about.
            const std::wstring resumeId = _btw.conversationOf ? _btw.conversationOf(*s) : std::wstring{};
            if (resumeId.empty())
            {
                seenOff();
                _answer(job.sessionId, BtwNoConversationTeamsHtml());
                LogNav(L"remote teams /btw " + ShortId(job.sessionId) + L" -> refused:no-conversation");
                return;
            }
            if (!_btw.ask)
            {
                seenOff();
                _answer(job.sessionId, BtwFailedTeamsHtml(L"side questions are not available here"));
                return;
            }
            bool readable = true;
            SideQuestionRequest request;
            request.sessionId = job.sessionId;
            request.resumeSessionId = resumeId == job.sessionId ? std::wstring{} : resumeId;
            request.workDir = s->workingDir.empty() ? s->liveCwd : s->workingDir;
            request.claudeExe = claudeExe;
            request.question = job.question;
            if (_btw.loadThread)
            {
                request.thread = _btw.loadThread(job.sessionId, readable);
            }
            const SideQuestionAnswer answer = _btw.ask(request); // BLOCKS: minutes at most
            const int64_t answeredAtMs = TeamsNowMs();
            seenOff();
            if (!answer.ok)
            {
                _answer(job.sessionId, BtwFailedTeamsHtml(answer.error));
                _log(L"[teams] " + ShortId(job.sessionId) + L" btw from Teams: no answer via " + SideQuestionViaWord(answer.via) + L" in " + std::to_wstring(answer.tookMs) +
                     L" ms: " + answer.error);
                LogNav(L"remote teams /btw " + ShortId(job.sessionId) + L" -> failed");
                return;
            }
            // The thread keeps real answers only (Claude Code's own rule: a placeholder is shown, never sent back as context).
            const size_t number = request.thread.exchanges.size() + 1;
            if (!answer.synthetic)
            {
                SideQuestionExchange exchange;
                exchange.question = job.question;
                exchange.response = answer.text;
                exchange.fallbackNotice = answer.fallbackNotice;
                exchange.askedAtMs = job.askedAtMs;
                exchange.answeredAtMs = answeredAtMs;
                exchange.via = answer.via;
                exchange.cacheReadTokens = answer.usageKnown ? answer.cacheReadTokens : -1;
                exchange.cacheWriteTokens = answer.usageKnown ? answer.cacheWriteTokens : -1;
                if (!readable || !_btw.saveExchange || !_btw.saveExchange(job.sessionId, exchange))
                {
                    _log(L"[teams] " + ShortId(job.sessionId) + L" btw answer not kept in the btw thread (its file could not be read or written)");
                }
            }
            const bool viaLink = answer.via == SideQuestionVia::Link;
            const std::wstring footer = Msg::BtwFooterText(viaLink, answer.usageKnown, answer.cacheReadTokens, answer.cacheWriteTokens, answer.inputTokens, answer.tookMs,
                                                           viaLink ? std::wstring{} : answer.linkSkipped);
            // Claude's words, so Claude's sign (BtwAnswerHtml writes it); an alert: the owner asked, and the answer took a while.
            _postReply(job.sessionId, BtwAnswerHtml(job.question, answer.text, answer.fallbackNotice, answeredAtMs, number, footer, answer.synthetic), AlertKind::TurnEnd,
                       OutboxPriority::Alert, 0);
            _log(L"[teams] " + ShortId(job.sessionId) + L" btw from Teams answered via " + SideQuestionViaWord(answer.via) + L" in " + std::to_wstring(answer.tookMs) + L" ms (" +
                 std::to_wstring(answer.text.size()) + L" chars, #" + std::to_wstring(number) +
                 (answer.usageKnown ? L"; cache read " + std::to_wstring(answer.cacheReadTokens) + L", written " + std::to_wstring(answer.cacheWriteTokens) : std::wstring{}) + L")");
            LogNav(L"remote teams /btw " + ShortId(job.sessionId) + L" -> answered:" + SideQuestionViaWord(answer.via));
        }
        catch (...)
        {
            // Rule #18: an exception that left the worker's thread would end the process. Recovery: one line in the thread.
            LogSwallowedException(L"TeamsService::_runBtw");
            try
            {
                seenOff();
                _answer(job.sessionId, BtwFailedTeamsHtml(L"it failed (hooks.log says why)"));
            }
            catch (...)
            {
                // std::bad_alloc while the line is queued: the answer is lost; the log above says why.
                LogSwallowedException(L"TeamsService::_runBtw (reply)");
            }
        }
    }

    // ===== the whole conversation as pictures (§8 📜) =========================================================================

    void TeamsService::_allScreenTeams(const std::wstring& sessionId, const std::wstring& args)
    {
        TurnsLevel defaultLevel = Msg::kAllScreenDefaultLevel;
        {
            std::lock_guard lk{ _mtx };
            defaultLevel = _allScreenLevel;
        }
        // A level named, "diffs", "last" (Telegram's parser): bare, the cog's default (Full unless set otherwise).
        const auto pick = Msg::ParseAllScreenArgs(args, defaultLevel);
        if (!pick)
        {
            _answer(sessionId, AllScreenUsageHtml(defaultLevel));
            return;
        }
        // Drawn from the TRANSCRIPT, never the terminal (ConversationImage.h): a fullscreen Claude Code keeps no scrollback, so
        // no window is asked, and a parked tab or a closed session draws as well as a live one. The lean read: no queue.
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s)
        {
            _answer(sessionId, L"This session is not known any more.");
            return;
        }
        if (s->kind != AgentKind::Claude)
        {
            _answer(sessionId, L"\U0001F4DC All Screen draws Claude Code conversations; this session runs Codex.");
            return;
        }
        std::wstring path = ResolveClaudeTranscriptPath(sessionId);
        if (path.empty() && !s->forkParentId.empty())
        {
            path = ResolveClaudeTranscriptPath(s->forkParentId); // a fork with no turn of its own shows its source (Telegram's rule)
        }
        if (path.empty())
        {
            _answer(sessionId, L"No transcript yet: the session has no conversation to draw.");
            return;
        }
        bool drawing = false;
        {
            // One drawing per session: a second press while the parts are drawn would post the whole conversation twice.
            std::lock_guard lk{ _mtx };
            drawing = !_allScreenSessions.insert(sessionId).second;
        }
        if (drawing)
        {
            // Answered after the lock: _answer takes _mtx itself (a std::mutex taken twice by one thread deadlocks).
            _answer(sessionId, L"<i>This conversation's pictures are being drawn already; they come in a moment.</i>");
            return;
        }
        // Takes the session's mark back on every path that starts no worker.
        const auto unmark = [this, &sessionId]() {
            std::lock_guard lk{ _mtx };
            _allScreenSessions.erase(sessionId);
        };
        if (_allScreenRenders.fetch_add(1) >= kAllScreenMaxRenders)
        {
            _allScreenRenders.fetch_sub(1);
            unmark();
            _answer(sessionId, L"<i>Another conversation is being drawn right now; ask again in a moment.</i>");
            return;
        }
        const std::wstring title = s->title;
        const TurnsLevel level = pick->level;
        const bool diffs = pick->diffs;
        const bool lastTurnOnly = pick->lastTurn;
        LogNav(L"remote teams allscreen " + ShortId(sessionId) + L" -> drawing " + TurnsLevelName(level) + (diffs ? L"+diffs" : L"") + (lastTurnOnly ? L"+last" : L""));
        try
        {
            // The worker holds the service only while it draws (a weak reference until then): an app quit mid-drawing loses the
            // remaining parts, nothing else.
            std::thread([self = weak_from_this(), sessionId, path, title, level, diffs, lastTurnOnly]() noexcept {
                const auto me = self.lock();
                if (!me)
                {
                    return; // the service is gone (an app quit): its counter and marks went with it
                }
                try
                {
                    ConversationImageOptions options;
                    options.level = level;
                    options.editDiffs = diffs; // every file change as a diff, whatever the level
                    options.lastTurnOnly = lastTurnOnly; // the newest turn only, numbered as in the whole conversation
                    options.image.maxPartHeightPx = kAllScreenPartHeightPx; // each part a post of its own (kImagePostMaxBytes)
                    const std::wstring levelName = TurnsLevelName(level);
                    const std::wstring titleLine = Msg::TgTitleLine(title, 120).empty() ? ShortId(sessionId) : Msg::TgTitleLine(title, 120);
                    size_t posted = 0;
                    size_t totalBytes = 0;
                    // Each part is queued as soon as it is drawn, so part 1 is on its way while part 2 is drawn (the session's
                    // lane keeps their order). A part past the post's bytes cap is told in words (_postImage).
                    options.onPart = [&](ConversationImagePart&& part) {
                        totalBytes += part.picture.png.size();
                        me->_postImage(sessionId,
                                       AllScreenCaptionHtml(titleLine, lastTurnOnly, levelName, diffs, part.index, part.count, part.firstTurn, part.lastTurn),
                                       part.picture.png);
                        ++posted;
                    };
                    const ConversationImageResult drawn = RenderConversationImages(path, options);
                    me->_log(L"[teams] conversation pictures of " + ShortId(sessionId) + L": " + levelName + (diffs ? L"+diffs" : L"") + (lastTurnOnly ? L"+last" : L"") + L", " +
                             std::to_wstring(posted) + L" of " + std::to_wstring(drawn.parts.size()) + L" part(s) posted, " + std::to_wstring(drawn.rows) + L" rows (" +
                             std::to_wstring(drawn.droppedRows) + L" left out), " + std::to_wstring(totalBytes / 1024) + L" KB, drawn in " + std::to_wstring(drawn.drawMs) +
                             L" ms" + (drawn.error.empty() ? std::wstring{} : L" - failed: " + drawn.error));
                    const std::wstring what = lastTurnOnly ? L"The last turn" : L"The conversation";
                    if (!drawn.error.empty())
                    {
                        me->_answer(sessionId, posted == 0 ? what + L" could not be drawn: " + Msg::TgEscapeHtml(drawn.error) :
                                                             what + L"'s pictures stopped after part " + std::to_wstring(posted) + L": " + Msg::TgEscapeHtml(drawn.error));
                    }
                    else if (drawn.droppedRows > 0)
                    {
                        me->_answer(sessionId, AllScreenCutNoticeHtml(lastTurnOnly, drawn.parts.size(), drawn.droppedRows, drawn.droppedThroughTurn, level, diffs));
                    }
                }
                catch (...)
                {
                    // Rule #18: an exception escaping a std::thread would end the process. Recovery: the parts posted stay; no line
                    // says why the rest is missing (hooks.log does).
                    LogSwallowedException(L"TeamsService::_allScreenTeams (worker)");
                }
                me->_allScreenRenders.fetch_sub(1);
                try
                {
                    std::lock_guard lk{ me->_mtx };
                    me->_allScreenSessions.erase(sessionId);
                }
                catch (...)
                {
                    // std::system_error from the lock: the mark stays, and the next request for this session hears "being drawn".
                    LogSwallowedException(L"TeamsService::_allScreenTeams (unmark)");
                }
            }).detach();
        }
        catch (...)
        {
            // The worker could not start (std::system_error, std::bad_alloc copying its arguments): nothing is drawing, so the
            // count goes back and the session is unmarked.
            _allScreenRenders.fetch_sub(1);
            unmark();
            LogSwallowedException(L"TeamsService::_allScreenTeams");
            _answer(sessionId, L"The pictures could not be started (hooks.log says why).");
        }
    }

    // ===== a fork from Teams (§8 🔀) ==========================================================================================

    void TeamsService::_forkTeams(const std::wstring& sessionId, const std::wstring& model)
    {
        if (!_hooks.launchAnswered)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        // The full record: its kind, state and folder decide (one queue copy per press).
        const auto s = _registry->Get(sessionId);
        if (!s)
        {
            _answer(sessionId, L"This session is not known any more.");
            return;
        }
        if (s->workingDir.empty())
        {
            _answer(sessionId, L"The session's folder is not known: fork it at the PC.");
            return;
        }
        ForkQuestionData data;
        data.dir = s->workingDir;
        data.title = s->title;
        data.model = model;
        if (s->kind != AgentKind::Claude)
        {
            // A Codex fork (`codex fork`) has no Claude Code resume to stop: nothing to ask (Telegram's rule).
            _launchForkTeams(sessionId, data, ForkTurnChoice::Uninterrupted);
            return;
        }
        const bool sourceRunning = s->live && (s->state == SessionState::Running || s->state == SessionState::NeedsApproval);
        // HOOKS.md "Interrupted turns", the one rule of the PC's fork seams and the Telegram bot: situation B is offered while
        // Agentmaster may take API errors back (resumeApiErrorTurns), situation C always. AssessForkContinuation never throws
        // (a failure is "do not ask", logged).
        const AppSettings settings = LoadAppSettings();
        const ForkContinuationOutlook outlook =
            AssessForkContinuation(sessionId, sourceRunning, s->workingDir, ResolveSessionEnv(settings, s->workingDir), settings.resumeApiErrorTurns, /*considerUserInterrupt*/ true);
        if (!outlook.ask)
        {
            LogNav(L"remote teams fork " + ShortId(sessionId) + L" -> not asked: " + outlook.why);
            _launchForkTeams(sessionId, data, ForkTurnChoice::Uninterrupted);
            return;
        }
        // The words the question needs, read from the outlook here so ForkQuestionHtml stays pure.
        ForkQuestionFacts facts;
        facts.sourceRunning = sourceRunning;
        const bool switchOff = ClassifyAutoContinueAtRestart(outlook.autoContinue.on, outlook.autoContinue.fromSettingsFile) == AutoContinueAtRestart::OffInSettings;
        if (outlook.apiError)
        {
            facts.situation = ForkSituation::ApiError;
            facts.errorText = outlook.apiErrorPlan.errorText;
            facts.switchOffInSettings = switchOff;
        }
        else if (outlook.userInterrupt)
        {
            facts.situation = ForkSituation::UserInterrupt;
            facts.duringToolUse = outlook.interruptPlan.duringToolUse;
            facts.sendsPromptAgain = outlook.interruptPlan.targetKind == L"prompt";
            facts.promptText = outlook.interruptPlan.targetText;
            facts.switchOffInSettings = switchOff;
        }
        else
        {
            facts.situation = ForkSituation::Continues;
            facts.droppedTool = outlook.tail.droppedTool;
        }
        data.situation = facts.situation;
        _askForkTeams(sessionId, s->title, data, facts);
    }

    void TeamsService::_askForkTeams(const std::wstring& sessionId, const std::wstring& title, const ForkQuestionData& data, const ForkQuestionFacts& facts)
    {
        const std::wstring payload = ForkQuestionPayload(data);
        // Watched from its answer on (the watch needs its id), for an hour: the owner's 1️⃣ / 2️⃣ / ❌ decides (_watchedAction).
        _postReply(sessionId, ForkQuestionHtml(title, facts), AlertKind::None, OutboxPriority::Answer, 0, [this, sessionId, payload](const GraphResult& r) {
            try
            {
                if (!r.Ok())
                {
                    return;
                }
                const std::wstring id = r.body.StrAt(L"id");
                if (id.empty())
                {
                    return;
                }
                std::lock_guard lk{ _mtx };
                const auto it = _state.threads.find(sessionId);
                if (it == _state.threads.end())
                {
                    return;
                }
                Watched w;
                w.messageId = id;
                w.rootId = it->second.rootId;
                w.kind = MessageKind::ForkChoice;
                w.sessionId = sessionId;
                w.payload = payload;
                w.expiresMs = TeamsNowMs() + kForkQuestionMs;
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the question is posted but not watched: its numbers do nothing; the owner presses 🔀 again.
                LogSwallowedException(L"TeamsService::_askForkTeams (watch)");
            }
        });
        LogNav(L"remote teams fork " + ShortId(sessionId) + L" -> asked (" + ForkSituationWord(facts.situation) + L")");
    }

    void TeamsService::_launchForkTeams(const std::wstring& sourceId, const ForkQuestionData& data, ForkTurnChoice choice)
    {
        if (!_hooks.launchAnswered)
        {
            _answer(sourceId, L"Not available here.");
            return;
        }
        RemoteLaunchRequest req;
        req.kind = RemoteLaunchRequest::Kind::Fork;
        req.sessionId = sourceId;
        req.dir = data.dir;
        req.title = data.title; // the source's: the window derives the fork's own ("(fork)", "(fork 2)" …, DeriveForkTitle)
        req.model = data.model;
        req.forkTurn = choice;
        LaunchAsk launch;
        launch.askedIn = sourceId;
        launch.kind = LaunchAsk::Kind::Fork;
        launch.folder = data.dir;
        {
            std::lock_guard lk{ _mtx };
            launch.runMs = _startedMs;
        }
        _answer(sourceId, L"\U0001F500 <i>Forking it into a new tab\x2026</i>");
        LogNav(L"remote teams fork " + ShortId(sourceId) + L" -> asking a window (" + ForkTurnChoiceName(choice) + L")");
        if (!_askWindow(req, launch))
        {
            _answer(sourceId, L"No window could open the fork: open Agentmaster at the PC, then press \U0001F500 again.");
            LogNav(L"remote teams fork " + ShortId(sourceId) + L" -> no window took it");
        }
    }

    void TeamsService::_newSessionTeams(const std::wstring& sessionId, const std::wstring& model)
    {
        if (!_hooks.launchAnswered)
        {
            _answer(sessionId, L"Not available here.");
            return;
        }
        // The lean record: only the folder is read.
        const auto s = _registry->GetWithoutQueue(sessionId);
        if (!s || s->workingDir.empty())
        {
            _answer(sessionId, L"The session's folder is not known: write a new post in the channel to open a session in a folder you pick.");
            return;
        }
        // Telegram's /newsession in a topic: a new session in the topic's session's folder, the settings' model unless one is
        // named, no title (the window derives one from the folder) and no first prompt (the owner writes it in the new thread).
        RemoteLaunchRequest req;
        req.kind = RemoteLaunchRequest::Kind::NewSession;
        req.dir = s->workingDir;
        req.model = model;
        LaunchAsk launch;
        launch.askedIn = sessionId;
        launch.kind = LaunchAsk::Kind::NewInFolder;
        launch.folder = s->workingDir;
        {
            std::lock_guard lk{ _mtx };
            launch.runMs = _startedMs;
        }
        _answer(sessionId, L"\U0001F195 <i>Opening a new session in</i> <code>" + Msg::TgEscapeHtml(s->workingDir) + L"</code>\x2026");
        LogNav(L"remote teams newsession " + ShortId(sessionId) + L" dir=" + s->workingDir + (model.empty() ? std::wstring{} : L" model=" + model) + L" -> asking a window");
        if (!_askWindow(req, launch))
        {
            _answer(sessionId, L"No window could open the session: open Agentmaster at the PC, then ask again.");
            LogNav(L"remote teams newsession " + ShortId(sessionId) + L" -> no window took it");
        }
    }

    bool TeamsService::_askWindow(const RemoteLaunchRequest& req, const LaunchAsk& launch) noexcept
    {
        try
        {
            if (!_hooks.launchAnswered)
            {
                return false;
            }
            // The answer may outlive the service (a window answers whenever its UI thread runs the request): a weak reference.
            // _onLaunchAnswered only queues it for the tick, so the window's thread never waits on _mtx.
            const std::weak_ptr<TeamsService> self = weak_from_this();
            return _hooks.launchAnswered(req, [self, launch](const RemoteLaunchOutcome& outcome) {
                if (const auto me = self.lock())
                {
                    me->_onLaunchAnswered(launch, outcome);
                }
            });
        }
        catch (...)
        {
            // Rule #18. Recovery: taken as not asked: the caller tells the owner, who asks again.
            LogSwallowedException(L"TeamsService::_askWindow");
            return false;
        }
    }

    void TeamsService::_settleThreadAsk(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome)
    {
        const bool isFork = launch.kind == LaunchAsk::Kind::Fork; // else NewInFolder: /newsession's new session
        const std::wstring logLead = std::wstring{ isFork ? L"remote teams fork " : L"remote teams newsession " } + ShortId(launch.askedIn);
        if (!RemoteLaunchOpened(outcome))
        {
            _answer(launch.askedIn, std::wstring{ isFork ? L"\U0001F500 The fork did not start. " : L"\U0001F195 The new session did not start. " } +
                                        Msg::TgEscapeHtml(RemoteLaunchRefusalText(outcome)));
            LogNav(logLead + L" -> " + RemoteLaunchResultName(outcome.result));
            return;
        }
        std::wstring title;
        if (const auto opened = _registry->GetWithoutQueue(outcome.sessionId))
        {
            title = opened->title;
        }
        {
            // The owner asked for it here: it gets a thread at the next pass, whatever Telegram's rule says of a new idle tab.
            std::lock_guard lk{ _mtx };
            _wantThread.insert(outcome.sessionId);
        }
        const std::wstring named = L"<b>" + Msg::TgEscapeHtml(title.empty() ? ShortId(outcome.sessionId) : title) + L"</b>";
        if (isFork)
        {
            _answer(launch.askedIn, L"\U0001F500 <i>Forked into a new tab:</i> " + named + (outcome.fresh ? L" (a NEW session: the source had no transcript to continue)" : L"") +
                                        L". Its own thread comes up in the channel.");
        }
        else
        {
            _answer(launch.askedIn, L"\U0001F195 <i>Opened a new session in the folder:</i> " + named + L". Its own thread comes up in the channel: write its first prompt there.");
        }
        LogNav(logLead + L" -> opened " + ShortId(outcome.sessionId) + (outcome.fresh ? L" (fresh)" : L""));
    }

    // ===== the 🔎 Search thread (§9.3) =======================================================================================

    void TeamsService::_searchRootStep(int64_t nowMs)
    {
        TeamsConfig config;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            // Posted once: with a search here (a factory), a source that can post, and this run's state loaded (it may hold
            // the root's id already).
            if (!_searchFactory || !_state.searchId.empty() || _searchPosting || nowMs < _searchRetryAtMs || _postsBy.empty() || !_stateLoaded)
            {
                return;
            }
            if (_state.adopting && nowMs - _startedMs < kAdoptHoldMaxMs)
            {
                // §15.11: the channel is being read for what this install posted before (a store that was lost). A Search
                // root that the read lists becomes the Search thread; a new one is posted only when the read found none.
                return;
            }
            _searchPosting = true;
            config = _config;
            owner = _owner;
        }
        const std::wstring html = SearchRootHtml();
        _rememberOwnPost(L"", html); // the poll never reads the new root as the owner's new post (which would open a session)
        OutboxItem item;
        item.priority = OutboxPriority::Card;
        item.op = GraphOp::Post;
        item.method = L"POST";
        item.path = ChannelMessagesPath(config.teamId, config.channelId);
        item.body = BuildPostJson(html, kSearchSubject, AlertKind::None, owner);
        item.what = L"search root post";
        item.done = [this](const GraphResult& r) {
            try
            {
                _journalPost(r, L""); // a root: this run's list
                const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
                std::lock_guard lk{ _mtx };
                _searchPosting = false;
                if (id.empty())
                {
                    _searchRetryAtMs = TeamsNowMs() + kLegendRetryMs; // tried again a minute later, as the legend
                    return;
                }
                _state.searchId = id;
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the root may stand without its id kept; the next run posts another (the old one is a
                // post of Agentmaster's, journaled, never read as the owner's).
                LogSwallowedException(L"TeamsService::_searchRootStep (answer)");
            }
        };
        _enqueue(std::move(item));
        _log(L"[teams] posting the Search thread's root");
    }

    void TeamsService::_searchStep(const InboundMessage& root)
    {
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        int64_t readTo = 0;
        int64_t started = 0;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            readTo = _searchReadToMs;
            started = _startedMs;
        }
        if (!http)
        {
            return;
        }
        // §15.12: first the owner's number emoji on the newest answer (a pick), then the replies — an emoji acts before a
        // reply written in the same moment, as in a session's thread. An emoji is an ACTION: it acts with `teamsInbound`
        // "actions" too (§15.6).
        try
        {
            _watchedStep(root.id);
        }
        catch (...)
        {
            // Rule #18. Recovery: the emoji are read again at the thread's next change; the replies are read below.
            LogSwallowedException(L"TeamsService::_searchStep (the answer's emoji)");
        }
        GraphResult replies;
        if (!_readGet(*http, RepliesPath(config.teamId, config.channelId, root.id) + L"?$top=" + std::to_wstring(kRepliesPerRead), L"search replies", replies) ||
            !replies.Ok())
        {
            return;
        }
        // Only requests written in this run: the run's start is the PC's time, and a reply's time is Graph's, so the start is
        // moved into Graph's clock first (§15.5; the read above is an answer, so the difference is known by now).
        readTo = (std::max)(readTo, started + _graphClockOffsetMs.load());
        std::vector<InboundMessage> fresh;
        {
            std::lock_guard lk{ _mtx };
            fresh = NewOwnerReplies(replies.body, _owner.id, _runOwnPosts, readTo, _config.foreignMarkers);
        }
        for (const InboundMessage& m : fresh)
        {
            if (_isRecentOwnPost(root.id, m))
            {
                continue; // Agentmaster's own answer, read before its post's answer journaled it
            }
            {
                std::lock_guard lk{ _mtx };
                _searchReadToMs = (std::max)(_searchReadToMs, m.createdMs); // each reply is read once
                _lastOwnerActionMs = TeamsNowMs(); // D-C14: the owner acts — a trigger of the pace; the thread is active
                _threadActiveMs[root.id] = _lastOwnerActionMs;
            }
            if (config.inbound != InboundMode::All)
            {
                // §15.6: a request, a pick or /clear in this thread is words written in Teams, and none act now. Said under
                // each (it was read once, above).
                _postToRoot(root.id, InboundOffSearchHtml(), {});
                continue;
            }
            const SearchReply reply = ClassifySearchReply(m.text);
            switch (reply.kind)
            {
            case SearchReplyKind::Clear:
            {
                std::shared_ptr<Msg::SearchBridge> bridge;
                {
                    std::lock_guard lk{ _mtx };
                    bridge = _search;
                    _searchRows.clear();
                    // §15.12: no answer's rows are known any more: the watched answer takes no pick (its emoji is then
                    // answered "not the newest answer").
                    _searchAnswerKey.clear();
                }
                if (bridge)
                {
                    bridge->Reset(); // the context, the record and the shown list; works on a parked conversation too
                }
                _postToRoot(root.id, L"\U0001F50E <i>The search conversation starts over.</i>", {});
                LogNav(L"remote teams search -> cleared");
                break;
            }
            case SearchReplyKind::Help:
                _postToRoot(root.id, SearchRootHtml(), {});
                break;
            case SearchReplyKind::Pick:
                _searchPick(root.id, reply.pick);
                break;
            case SearchReplyKind::Request:
            default:
            {
                if (reply.text.empty())
                {
                    break; // a picture or a file without words
                }
                const std::shared_ptr<Msg::SearchBridge> bridge = _ensureSearch();
                if (!bridge)
                {
                    _postToRoot(root.id, L"Search is not available here.", {});
                    break;
                }
                // Said before the ask: the answer (seconds later, on the agent's thread) goes into the same lane after it.
                _postToRoot(root.id, L"\U0001F50E <i>Searching\x2026</i>", {});
                const uint64_t turn = bridge->Ask(reply.text);
                if (turn == 0)
                {
                    _postToRoot(root.id, L"<i>A search is running: ask again when it has answered.</i>", {});
                    break;
                }
                LogNav(L"remote teams search -> asked (turn " + std::to_wstring(turn) + L", " + std::to_wstring(reply.text.size()) + L" chars)");
                break;
            }
            }
        }
    }

    std::shared_ptr<Msg::SearchBridge> TeamsService::_ensureSearch()
    {
        Msg::SearchBridgeFactory factory;
        std::wstring thinking;
        {
            std::lock_guard lk{ _mtx };
            if (_search)
            {
                return _search;
            }
            factory = _searchFactory;
            thinking = _searchThinking;
        }
        if (!factory)
        {
            return nullptr;
        }
        // Made outside the lock: the factory may make the conversation (its worker thread) and read the settings. The sink holds
        // the service weakly: the conversation outlives every bridge.
        const std::weak_ptr<TeamsService> self = weak_from_this();
        std::shared_ptr<Msg::SearchBridge> made{ factory(
            [self](const Msg::SearchBridgeEvent& ev) {
                if (const auto me = self.lock())
                {
                    me->_onSearchEvent(ev);
                }
            },
            thinking) };
        // `lk` is declared after `made`, so it unlocks first: a bridge that lost a race is destroyed (detached) outside the lock.
        std::lock_guard lk{ _mtx };
        if (!_search)
        {
            _search = std::move(made);
        }
        return _search;
    }

    void TeamsService::_onSearchEvent(const Msg::SearchBridgeEvent& ev) noexcept
    {
        try
        {
            std::wstring rootId;
            {
                std::lock_guard lk{ _mtx };
                rootId = _state.searchId;
            }
            if (rootId.empty())
            {
                return; // no Search thread in this run's channel: nowhere to answer
            }
            if (ev.kind == Msg::SearchBridgeEvent::Kind::Failed)
            {
                _postToRoot(rootId, L"\x26A0 " + Msg::TgEscapeHtml(ev.text.empty() ? std::wstring{ L"The search failed." } : ev.text), {});
                LogNav(L"remote teams search -> failed");
                return;
            }
            if (ev.kind != Msg::SearchBridgeEvent::Kind::Answer)
            {
                return; // Searching and Shown are quiet: the Answer carries the rows (the bridge hands the last Shown to it)
            }
            std::vector<SearchListing> rows;
            rows.reserve(ev.rows.size());
            for (const Msg::SearchRow& row : ev.rows)
            {
                SearchListing listing;
                listing.sessionId = row.sessionId;
                listing.title = row.title;
                listing.dir = row.dir;
                listing.lastActivityMs = row.lastActivityMs;
                listing.prompts = row.prompts;
                listing.why = row.why;
                // Where it stands NOW (a pick reads it again): ▶ for a session a tab hosts.
                if (const auto s = _registry->GetWithoutQueue(row.sessionId))
                {
                    listing.open = s->live;
                }
                rows.push_back(std::move(listing));
            }
            const size_t count = rows.size();
            const std::wstring html = SearchAnswerHtml(ev.text, rows, TeamsNowMs());
            std::wstring key;
            {
                // The picks read THIS answer's rows: an answer that listed nothing leaves no rows to pick.
                std::lock_guard lk{ _mtx };
                _searchRows = std::move(rows);
                // §15.12: this answer is the newest one. Its key names the run and its count in it; the watches of the
                // answers before it end here (their rows are gone: an emoji on one of them could only pick a wrong session).
                key = std::to_wstring(_startedMs >= 0 ? _startedMs % 100'000'000 : 0) + L"-" + std::to_wstring(++_searchAnswerSerial);
                _searchAnswerKey = key;
                const size_t before = _state.watched.size();
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(),
                                                    [&rootId](const Watched& w) { return w.kind == MessageKind::Step && w.rootId == rootId && IsSearchAnswerPayload(w.payload); }),
                                     _state.watched.end());
                if (_state.watched.size() != before)
                {
                    _stateDirty = true;
                }
            }
            // An answer that lists sessions is watched from its answer on (its id): the owner's number emoji on it picks.
            std::function<void(const GraphResult&)> watchIt;
            if (count > 0)
            {
                watchIt = [this, rootId, key](const GraphResult& r) {
                    try
                    {
                        const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
                        if (id.empty())
                        {
                            return; // not posted: the picks are typed numbers
                        }
                        std::lock_guard lk{ _mtx };
                        if (_searchAnswerKey != key)
                        {
                            return; // a newer answer came meanwhile: this one's rows are gone
                        }
                        Watched w;
                        w.messageId = id;
                        w.rootId = rootId;
                        w.kind = MessageKind::Step;
                        w.payload = SearchAnswerPayload(key);
                        w.expiresMs = TeamsNowMs() + kSearchAnswerWatchMs;
                        _state.watched.push_back(std::move(w));
                        _stateDirty = true;
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the answer is posted but not watched: its picks are typed numbers.
                        LogSwallowedException(L"TeamsService::_onSearchEvent (the answer's watch)");
                    }
                };
            }
            _postToRoot(rootId, html, watchIt);
            LogNav(L"remote teams search -> answered (" + std::to_wstring(count) + L" sessions)");
        }
        catch (...)
        {
            // Rule #18. Recovery: this answer is not posted; the owner asks again.
            LogSwallowedException(L"TeamsService::_onSearchEvent");
        }
    }

    void TeamsService::_searchPick(const std::wstring& rootId, int pick)
    {
        SearchListing row;
        bool found = false;
        {
            std::lock_guard lk{ _mtx };
            if (pick >= 1 && static_cast<size_t>(pick) <= _searchRows.size())
            {
                row = _searchRows[static_cast<size_t>(pick) - 1];
                found = true;
            }
        }
        if (!found)
        {
            _postToRoot(rootId, L"No session " + std::to_wstring(pick) + L" in the last answer: search first, then reply with a number it listed.", {});
            return;
        }
        // Where it stands NOW, and the title the PC shows (the registry's, else the agent's).
        const auto s = _registry->GetWithoutQueue(row.sessionId);
        const std::wstring title = s && !s->title.empty() ? s->title : (row.title.empty() ? ShortId(row.sessionId) : row.title);
        const std::wstring named = L"<b>" + Msg::TgEscapeHtml(Msg::TgOneLineTitle(title)) + L"</b>";
        if (s && s->live)
        {
            // Open in a tab: a link to its thread, or a thread now (the owner asked about it here).
            std::wstring link;
            {
                std::lock_guard lk{ _mtx };
                if (const auto it = _state.threads.find(row.sessionId); it != _state.threads.end())
                {
                    link = it->second.webUrl;
                }
                else
                {
                    _wantThread.insert(row.sessionId);
                }
            }
            _postToRoot(rootId,
                        L"\x25B6 " + named + L" is open in a tab" +
                            (link.empty() ? std::wstring{ L": its thread comes up in the channel." } : L": <a href=\"" + Msg::detail::TgEscapeHtmlAttribute(link) + L"\">its thread</a>."),
                        {});
            LogNav(L"remote teams search pick " + std::to_wstring(pick) + L" " + ShortId(row.sessionId) + L" -> open already");
            return;
        }
        if (!_hooks.launchAnswered)
        {
            _postToRoot(rootId, named + L" is closed, and resuming is not available here: resume it from the Sessions page at the PC.", {});
            return;
        }
        // Closed: resumed into a tab (the registry's folder, else the agent's).
        const std::wstring dir = s && !s->workingDir.empty() ? s->workingDir : row.dir;
        if (dir.empty())
        {
            _postToRoot(rootId, named + L" is closed and its folder is not known: resume it from the Sessions page at the PC.", {});
            return;
        }
        RemoteLaunchRequest req;
        req.kind = RemoteLaunchRequest::Kind::Resume;
        req.sessionId = row.sessionId;
        req.dir = dir;
        req.title = s ? s->title : row.title;
        LaunchAsk launch;
        launch.kind = LaunchAsk::Kind::SearchPick;
        launch.rootId = rootId;
        launch.folder = dir;
        {
            std::lock_guard lk{ _mtx };
            launch.runMs = _startedMs;
        }
        _postToRoot(rootId, L"\x25B6 <i>Resuming</i> " + named + L" <i>into a tab\x2026</i>", {});
        LogNav(L"remote teams search pick " + std::to_wstring(pick) + L" " + ShortId(row.sessionId) + L" -> resume asked");
        if (!_askWindow(req, launch))
        {
            _postToRoot(rootId, L"No window could open it: open Agentmaster at the PC, then pick it again.", {});
            LogNav(L"remote teams search pick " + ShortId(row.sessionId) + L" -> no window took it");
        }
    }

    void TeamsService::_searchEmojiPick(const Watched& w, int pick, const std::wstring& emoji)
    {
        // Consumed first: the answer's reactions stay free for the next pick.
        _react(w.rootId, w.messageId, emoji, false);
        bool newest = false;
        {
            std::lock_guard lk{ _mtx };
            newest = !_searchAnswerKey.empty() && w.payload == SearchAnswerPayload(_searchAnswerKey);
            if (!newest)
            {
                // An answer of an earlier run, or one a newer answer replaced: its rows are not known, so its watch ends.
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&w](const Watched& x) { return x.messageId == w.messageId; }),
                                     _state.watched.end());
                _stateDirty = true;
            }
        }
        if (!newest)
        {
            _postToRoot(w.rootId, SearchOldAnswerHtml(), {});
            LogNav(L"remote teams search emoji " + std::to_wstring(pick) + L" -> not the newest answer");
            return;
        }
        _searchPick(w.rootId, pick); // the same path as a typed number: an open session is named, a closed one resumed
    }

    void TeamsService::_settleSearchPick(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome)
    {
        if (!RemoteLaunchOpened(outcome))
        {
            _postToRoot(launch.rootId, L"\x25B6 It did not open. " + Msg::TgEscapeHtml(RemoteLaunchRefusalText(outcome)), {});
            LogNav(L"remote teams search resume -> " + std::wstring{ RemoteLaunchResultName(outcome.result) });
            return;
        }
        std::wstring title;
        if (const auto opened = _registry->GetWithoutQueue(outcome.sessionId))
        {
            title = opened->title;
        }
        {
            // The owner asked for it here: it gets a thread at the next pass, whatever Telegram's rule says of an idle tab.
            std::lock_guard lk{ _mtx };
            _wantThread.insert(outcome.sessionId);
        }
        const std::wstring named = L"<b>" + Msg::TgEscapeHtml(title.empty() ? ShortId(outcome.sessionId) : Msg::TgOneLineTitle(title)) + L"</b>";
        const std::wstring said = outcome.result == RemoteLaunchResult::AlreadyOpen ?
                                      L"\x25B6 " + named + L" was open already." :
                                      L"\x25B6 <i>Resumed</i> " + named + L" <i>into a tab</i>" + (outcome.fresh ? L" (a NEW session: its transcript is gone)" : L"") + L".";
        _postToRoot(launch.rootId, said + L" Its thread comes up in the channel.", {});
        LogNav(L"remote teams search resume " + ShortId(outcome.sessionId) + L" -> " + RemoteLaunchResultName(outcome.result));
    }

    // ===== a new session from a new post (§9.1) ==============================================================================

    void TeamsService::_postToRoot(const std::wstring& rootId, const std::wstring& html, std::function<void(const GraphResult&)> onDone, AlertKind alert, bool evenSilent)
    {
        TeamsConfig config;
        Owner owner;
        {
            std::lock_guard lk{ _mtx };
            config = _config;
            owner = _owner;
            if (alert != AlertKind::None)
            {
                _lastAlertMs = TeamsNowMs(); // D-C14: an alert is a trigger of the poll's pace
            }
        }
        _rememberOwnPost(rootId, html); // the poll knows it as Agentmaster's even before its answer journals it
        OutboxItem item;
        // A reply that alerts (§15.10: the reader is lost) goes with the alerts; every other one is an answer.
        item.priority = alert == AlertKind::None ? OutboxPriority::Answer : OutboxPriority::Alert;
        item.op = GraphOp::Post;
        item.method = L"POST";
        item.path = RepliesPath(config.teamId, config.channelId, rootId);
        item.body = BuildPostJson(html, L"", alert, owner);
        item.evenSilent = evenSilent;
        item.rootId = rootId;
        item.what = L"reply under post " + rootId;
        item.lane = L"post:" + rootId; // no session's lane (the post is no thread yet): its replies keep their order
        item.done = [this, onDone, rootId](const GraphResult& r) {
            _journalPost(r, rootId); // a session's thread: its row; any other post's thread: this run's list
            if (onDone)
            {
                onDone(r);
            }
        };
        _enqueue(std::move(item));
    }

    std::vector<std::wstring> TeamsService::_wizardFolders()
    {
        std::vector<SessionFolderFacts> facts;
        if (_registry)
        {
            for (const auto& sample : _registry->PlaceSamples())
            {
                facts.push_back(SessionFolderFacts{ sample.workingDir, sample.inferredWorkingDir, sample.lastActivityUnixMs });
            }
        }
        // The machine's temp folders are left out: a session started there is a probe, never a place to work.
        std::vector<std::wstring> scratchRoots;
        try
        {
            for (const auto& tempRoot : CollectMachineTempRoots())
            {
                scratchRoots.push_back(NormDirKey(TrimFolderPath(tempRoot)));
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: no scratch roots: a temp folder a session ran in may be offered; nothing else changes.
            LogSwallowedException(L"TeamsService::_wizardFolders (temp roots)");
        }
        const uint64_t probeStartTick = ::GetTickCount64(); // the list's whole budget counts from here
        const Msg::NewThreadLists lists = Msg::BuildNewThreadLists(
            facts,
            scratchRoots,
            [probeStartTick](const std::wstring& path) {
                // A UNC path is listed unchecked: an offline share would hold the poll thread for the network's timeout.
                if (path.size() >= 2 && (path[0] == L'\\' || path[0] == L'/') && (path[1] == L'\\' || path[1] == L'/'))
                {
                    return true;
                }
                // What is left of the budget, at most one folder's share; 0 once it is spent (the probe then only starts, and
                // its answer serves the next list).
                const uint64_t spentMs = ::GetTickCount64() - probeStartTick;
                const uint32_t waitMs = spentMs >= Msg::kNewThreadListProbeBudgetMs ?
                                            0 :
                                            static_cast<uint32_t>((std::min<uint64_t>)(Msg::kNewThreadListProbeEachMs, Msg::kNewThreadListProbeBudgetMs - spentMs)); // (std::min): the <windows.h> macro
                // Only a folder known to be gone is left out; one that did not answer is listed (the pick checks it again).
                return SharedFolderProber().Probe(path, waitMs, Msg::kNewThreadListProbeMaxAgeMs) != FolderProbeAnswer::NotFolder;
            },
            kWizardMaxFolders);
        std::vector<std::wstring> folders;
        for (const Msg::NewThreadFolder& f : lists.recent)
        {
            folders.push_back(f.path);
        }
        return folders;
    }

    void TeamsService::_startWizard(const InboundMessage& root)
    {
        const std::wstring prompt = detail::Trim(root.text);
        if (prompt.empty())
        {
            return; // a post without words (a picture alone): no first prompt to start with
        }
        bool wordsAllowed = false;
        {
            std::lock_guard lk{ _mtx };
            if (!_wizardRoots.insert(root.id).second)
            {
                return; // this run started one for this post already (every reply under the post changes it again)
            }
            // §15.9: and no later run starts another — the post is handled once (an offer's ✅ comes here with the mark set
            // by the offer already; the stamp then stays the offer's).
            _state.doneRoots.emplace(root.id, TeamsNowMs());
            _stateDirty = true;
            _lastOwnerActionMs = TeamsNowMs(); // the owner just wrote: a trigger of the pace (D-C14), so the pick is read soon
            _threadActiveMs[root.id] = _lastOwnerActionMs;
            wordsAllowed = _config.inbound == InboundMode::All;
        }
        if (!wordsAllowed)
        {
            // §15.6: the post's words would be a session's first prompt, and no words from Teams reach Claude now. Said once
            // under the post (the marks above keep it at once); no step is asked.
            _postToRoot(root.id, InboundOffPostHtml(), {});
            LogNav(L"remote teams new post " + root.id + L" -> not opened: teamsInbound allows no words from Teams");
            return;
        }
        if (!_hooks.launchAnswered)
        {
            // A host that cannot open a tab and answer (a test harness): said once, no step asked.
            _postToRoot(root.id, L"A new session cannot be opened from Teams here: open it at the PC.", {});
            return;
        }
        if (const std::wstring why = _startBlockedWhy(); !why.empty())
        {
            // §15.12: the PC can start no session now (it has no PowerShell 7). Said under the post with the PC's own
            // reason, and no step is asked: three picks that end in a refusal would only cost the owner's time. The post
            // is done (its marks above): the owner writes a new one when the PC can start sessions again.
            _postToRoot(root.id, L"\x26A0 " + TeamsHtmlFromTelegramHtml(Msg::TgEscapeHtml(why)) + L"<br><i>Write a new post when that is fixed.</i>", {});
            LogNav(L"remote teams new post " + root.id + L" -> not opened: the PC can start no session now");
            return;
        }
        WizardData data;
        data.prompt = prompt;
        data.webUrl = root.webUrl;
        _wizardEnterFolder(root.id, std::move(data));
    }

    std::wstring TeamsService::_startBlockedWhy() noexcept
    {
        try
        {
            return _hooks.startBlocked ? _hooks.startBlocked() : std::wstring{};
        }
        catch (...)
        {
            // Rule #18. Recovery: read as "a session can start": the launch itself then says what stopped it.
            LogSwallowedException(L"TeamsService::_startBlockedWhy");
            return {};
        }
    }

    void TeamsService::_postWizardStep(const std::wstring& rootId, const WizardData& data, const std::wstring& html)
    {
        const std::wstring payload = WizardPayload(data);
        // The step is watched from its answer on (the watch needs its id): a number emoji on it picks. Its data rides the
        // watch, so a restart in between still knows the words, what the earlier steps took, and the list.
        _postToRoot(rootId, html, [this, rootId, payload](const GraphResult& r) {
            try
            {
                const std::wstring id = r.Ok() ? r.body.StrAt(L"id") : std::wstring{};
                std::lock_guard lk{ _mtx };
                if (id.empty())
                {
                    // The step did not go: the post's next change starts its steps again (by its age then: the steps, an
                    // offer, or nothing). What an earlier step took is asked again: a pick is cheaper than a lost post.
                    _wizardRoots.erase(rootId);
                    _state.doneRoots.erase(rootId);
                    _stateDirty = true;
                    return;
                }
                Watched w;
                w.messageId = id;
                w.rootId = rootId;
                w.kind = MessageKind::Step;
                w.payload = payload;
                w.expiresMs = TeamsNowMs() + kWizardStepMs;
                _state.watched.push_back(std::move(w));
                _stateDirty = true;
            }
            catch (...)
            {
                // Rule #18. Recovery: the step is posted but not watched: its pick does nothing; the owner writes a new post.
                LogSwallowedException(L"TeamsService::_postWizardStep (the step's watch)");
            }
        });
    }

    void TeamsService::_wizardEnterFolder(const std::wstring& rootId, WizardData data)
    {
        data.step = WizardStep::Folder;
        data.periodMs = 0;
        NewSessionDefault def;
        {
            std::lock_guard lk{ _mtx };
            def = _state.newSessionDefaults.folder;
        }
        if (NewSessionDefaultRuns(def, TeamsNowMs()))
        {
            // The default's folder is checked like a pick (a FRESH bounded probe): it can be gone since the default was made.
            const FolderProbeAnswer probe = SharedFolderProber().Probe(def.value, Msg::kNewThreadPickProbeWaitMs, 0);
            const std::wstring shown = L"<code>" + Msg::TgEscapeHtml(def.value) + L"</code>";
            if (probe == FolderProbeAnswer::Folder)
            {
                data.folder = def.value;
                data.used.push_back(WizardDefaultUse{ WizardStep::Folder, def.untilMs, false });
                LogNav(L"remote teams new post " + rootId + L" -> folder taken by its default");
                _wizardEnterModel(rootId, std::move(data));
                return;
            }
            if (probe == FolderProbeAnswer::NotFolder)
            {
                // A default that can take no step any more ENDS: it would be refused at every post until its period ran out.
                {
                    std::lock_guard lk{ _mtx };
                    StopNewSessionDefault(_state.newSessionDefaults, WizardStep::Folder);
                    _stateDirty = true;
                }
                _postToRoot(rootId, L"Your default folder " + shown + L" is not there any more: its default ended.", {});
                LogNav(L"remote teams new post " + rootId + L" -> the default folder is gone: its default ended");
            }
            else
            {
                // It did not answer (a sleeping disk, a share): the default stays, and this post picks its folder.
                _postToRoot(rootId, L"Your default folder " + shown + L" did not answer: pick a folder for this post.", {});
                LogNav(L"remote teams new post " + rootId + L" -> the default folder did not answer");
            }
        }
        data.folders = _wizardFolders();
        _postWizardStep(rootId, data, WizardFolderStepHtml(data.prompt, data.folders));
        LogNav(L"remote teams new post " + rootId + L" -> folder step (" + std::to_wstring(data.folders.size()) + L" folders)");
    }

    Msg::LaunchMenuInfo TeamsService::_launchMenu() noexcept
    {
        try
        {
            Msg::LaunchMenuSource source;
            std::wstring spec;
            {
                std::lock_guard lk{ _mtx };
                source = _launchMenuSource;
                spec = _launchModelsSpec;
            }
            // Outside the lock: the menu reads the presets file (stamp-cached under its own lock).
            return source ? source(spec) : Msg::LaunchMenuInfo{};
        }
        catch (...)
        {
            // Rule #18. Recovery: an empty menu — the model step offers the settings' model and a typed id only, and a
            // typed preset is answered "not in the launch menu".
            LogSwallowedException(L"TeamsService::_launchMenu");
            return Msg::LaunchMenuInfo{};
        }
    }

    void TeamsService::_wizardEnterModel(const std::wstring& rootId, WizardData data)
    {
        data.step = WizardStep::Model;
        data.periodMs = 0;
        std::wstring settingsModel;
        NewSessionDefault def;
        {
            std::lock_guard lk{ _mtx };
            settingsModel = _settingsModel;
            def = _state.newSessionDefaults.model;
        }
        const Msg::LaunchMenuInfo info = _launchMenu();
        switch (ModelDefaultVerdict(def, info.entries, TeamsNowMs()))
        {
        case WizardDefaultVerdict::Take:
            data.modelTarget = def.value;
            // The settings' model is a RULE (whatever the settings name now): its name is today's, not the default's day's.
            data.modelLabel = def.value.empty() ? WizardSettingsModelLabel(settingsModel) : def.label;
            data.used.push_back(WizardDefaultUse{ WizardStep::Model, def.untilMs, false });
            LogNav(L"remote teams new post " + rootId + L" -> model taken by its default");
            _wizardEnterWindow(rootId, std::move(data));
            return;
        case WizardDefaultVerdict::Gone:
        {
            // A preset the launch menu lost cannot launch: its default ends, and this post picks its model.
            {
                std::lock_guard lk{ _mtx };
                StopNewSessionDefault(_state.newSessionDefaults, WizardStep::Model);
                _stateDirty = true;
            }
            _postToRoot(rootId, L"Your default model <b>" + Msg::TgEscapeHtml(def.label.empty() ? def.value : def.label) + L"</b> is no longer in the launch menu: its default ended.", {});
            LogNav(L"remote teams new post " + rootId + L" -> the default model is gone from the menu: its default ended");
            break;
        }
        case WizardDefaultVerdict::None:
        default:
            break;
        }
        data.models = BuildWizardModelChoices(settingsModel, info.entries);
        _postWizardStep(rootId, data, WizardModelStepHtml(data.prompt, data.folder, data.models));
        LogNav(L"remote teams new post " + rootId + L" -> model step (" + std::to_wstring(data.models.size()) + L" choices)");
    }

    void TeamsService::_wizardEnterWindow(const std::wstring& rootId, WizardData data)
    {
        data.step = WizardStep::Window;
        data.periodMs = 0;
        int64_t runMs = 0;
        bool onCaller = false;
        {
            std::lock_guard lk{ _mtx };
            runMs = _startedMs;
            onCaller = _censusOnCaller;
        }
        const auto census = _hooks.windowCensus;
        if (!census)
        {
            _wizardWindows(rootId, std::move(data), Msg::NewThreadWindowPlan{}, runMs); // a host without windows to ask: the PC's own choice
            return;
        }
        const std::shared_ptr<SessionRegistry> registry = _registry;
        const std::weak_ptr<TeamsService> self = weak_from_this();
        // The census and the plan. It BLOCKS until every window answered from its UI thread (up to kNewThreadCensusTimeoutMs),
        // so it never runs on the poll thread in the app. It holds the service weakly: a stop does not wait for it.
        auto work = [self, rootId, runMs, census, registry](WizardData carried) noexcept {
            Msg::NewThreadWindowPlan plan;
            try
            {
                std::vector<WindowCensus> windows;
                try
                {
                    windows = census(Msg::kNewThreadCensusTimeoutMs);
                }
                catch (...)
                {
                    // Rule #18. Recovery: no window answered — the launch goes to the PC's own choice of window.
                    LogSwallowedException(L"TeamsService (new session: the windows' census)");
                }
                // The registry's facts per tab (the census reports only each window's strip): where each session works and
                // how new it is. A lean copy (no queues).
                std::unordered_map<std::wstring, Msg::NewThreadTabFacts> facts;
                if (registry)
                {
                    for (const auto& s : registry->SnapshotLiveForCards())
                    {
                        Msg::NewThreadTabFacts f;
                        f.dirKey = NormDirKey(TrimFolderPath(s.workingDir));
                        f.worksInKey = s.inferredWorkingDir.empty() ? std::wstring{} : NormDirKey(TrimFolderPath(s.inferredWorkingDir));
                        f.createdMs = s.createdUnixMs > 0 ? s.createdUnixMs : s.convCreatedUnixMs;
                        f.recentMs = MostRecentSortKeyMs(s);
                        facts.emplace(s.id, std::move(f));
                    }
                }
                plan = Msg::BuildNewThreadWindowPlan(windows, facts, NormDirKey(TrimFolderPath(carried.folder)), Msg::NewThreadFolderLeaf(carried.folder));
            }
            catch (...)
            {
                // Rule #18. Recovery: an empty plan — the launch goes on with the PC's own choice of window, instead of a
                // post that waits for a step that never comes.
                LogSwallowedException(L"TeamsService (new session: the window step)");
                plan = Msg::NewThreadWindowPlan{};
            }
            if (const auto me = self.lock())
            {
                me->_wizardWindows(rootId, std::move(carried), std::move(plan), runMs); // never throws
            }
        };
        if (onCaller)
        {
            work(std::move(data));
            return;
        }
        try
        {
            std::thread(work, std::move(data)).detach();
        }
        catch (...)
        {
            // Rule #18. Recovery: no thread for the census (std::system_error, or no memory for its arguments). `data` may
            // have been moved into the thread's arguments before the failure, so nothing here can go on with the post's
            // words: the post is answered instead, and the owner writes a new one (this post is marked done).
            LogSwallowedException(L"TeamsService::_wizardEnterWindow (start the census)");
            _postToRoot(rootId, L"The windows could not be asked: write a new post to try again.", {});
        }
    }

    void TeamsService::_wizardWindows(const std::wstring& rootId, WizardData data, Msg::NewThreadWindowPlan plan, int64_t runMs) noexcept
    {
        try
        {
            NewSessionDefault def;
            {
                std::lock_guard lk{ _mtx };
                if (_stopping || _startedMs != runMs)
                {
                    return; // the run that asked the windows ended (a stop, a changed channel): this run's state may be another channel's
                }
                def = _state.newSessionDefaults.window;
            }
            size_t index = 0;
            switch (WindowDefaultVerdict(def, plan, TeamsNowMs(), index))
            {
            case WizardDefaultVerdict::Take:
            {
                // The rule (an empty value) names the window of the folder's newest tab for THIS post; a window the owner
                // named is that window, as long as it is open.
                const WizardWindowChoice taken = WizardWindowChoiceOf(plan.windows[index], def.value.empty());
                data.used.push_back(WizardDefaultUse{ WizardStep::Window, def.untilMs, false });
                LogNav(L"remote teams new post " + rootId + L" -> window taken by its default");
                _launchFromWizard(rootId, data, &taken);
                return;
            }
            case WizardDefaultVerdict::Gone:
            {
                // The window the owner named closed: its default ends, and this post picks its window.
                {
                    std::lock_guard lk{ _mtx };
                    StopNewSessionDefault(_state.newSessionDefaults, WizardStep::Window);
                    _stateDirty = true;
                }
                _postToRoot(rootId, L"Your default window <b>" + Msg::TgEscapeHtml(def.label) + L"</b> is not open any more: its default ended.", {});
                LogNav(L"remote teams new post " + rootId + L" -> the default window is closed: its default ended");
                break;
            }
            case WizardDefaultVerdict::None:
            default:
                break;
            }
            if (plan.windows.empty())
            {
                // No window answered (or the host has no census): the PC's own choice of window, as before the window step.
                _launchFromWizard(rootId, data, nullptr);
                return;
            }
            if (plan.windows.size() == 1)
            {
                // One window: nothing to ask. Its tab opens right after the folder's newest tab when the window has one.
                const WizardWindowChoice only = WizardWindowChoiceOf(plan.windows[0], true);
                _launchFromWizard(rootId, data, &only);
                return;
            }
            data.windows = BuildWizardWindowChoices(plan);
            _postWizardStep(rootId, data, WizardWindowStepHtml(data.prompt, data.folder, data.modelLabel, data.windows));
            LogNav(L"remote teams new post " + rootId + L" -> window step (" + std::to_wstring(plan.windows.size()) + L" windows)");
        }
        catch (...)
        {
            // Rule #18. Recovery: the post gets no window step and no launch. It is said under the post when that still
            // works, so the owner does not wait for a session that will not come.
            LogSwallowedException(L"TeamsService::_wizardWindows");
            try
            {
                _postToRoot(rootId, L"The new session could not be opened (hooks.log says why): write a new post to try again.", {});
            }
            catch (...)
            {
                LogSwallowedException(L"TeamsService::_wizardWindows (the answer)");
            }
        }
    }

    void TeamsService::_wizardStep(const InboundMessage& root)
    {
        std::optional<Watched> watch;
        std::shared_ptr<GraphClient> http;
        TeamsConfig config;
        int64_t seenMs = 0;
        bool ended = false;
        {
            std::lock_guard lk{ _mtx };
            http = _http;
            config = _config;
            const auto it = std::find_if(_state.watched.begin(), _state.watched.end(), [&root](const Watched& w) { return w.kind == MessageKind::Step && w.rootId == root.id; });
            if (it != _state.watched.end())
            {
                if (root.deleted)
                {
                    // The owner deleted the post: its session is not wanted any more (nothing is posted under a deleted post).
                    _state.watched.erase(it);
                    _stateDirty = true;
                    _wizardRepliesMs.erase(root.id);
                    ended = true;
                }
                else
                {
                    watch = *it;
                    const auto seen = _wizardRepliesMs.find(root.id);
                    seenMs = seen == _wizardRepliesMs.end() ? int64_t{ 0 } : seen->second;
                }
            }
        }
        if (ended)
        {
            LogNav(L"remote teams new post " + root.id + L" -> deleted: its step ends");
            return;
        }
        if (!watch || !http)
        {
            return; // the step's answer has not come back yet (the watch needs its id), or the step ended (a pick, an expiry)
        }
        WizardData data = ParseWizardPayload(watch->payload);
        const std::wstring stepId = watch->messageId;
        // The owner's replies are read once: not those an earlier step read (the watch keeps that mark across a restart),
        // nor those this run read, nor any older than the post itself.
        int64_t readTo = (std::max)((std::max)(root.createdMs, data.readToMs), seenMs);
        const size_t choices = data.step == WizardStep::Model ? data.models.size() : (data.step == WizardStep::Window ? data.windows.size() : data.folders.size());
        // 1. The owner's number emoji on the step names a listed choice. The pick is only FOUND here, and applied after the
        //    replies were read (below): a period the owner typed just before the emoji arrives with the same poll, and the
        //    pick must be kept for it.
        std::optional<Reaction> picked; // the emoji that picks (the first one that names a listed choice)
        size_t pickedIndex = 0; // the choice it names (0-based), when `picked` is set
        GraphResult stepRead;
        if (!_readGet(*http, MessagePath(config.teamId, config.channelId, root.id, stepId), L"new session step", stepRead))
        {
            return; // no source can read now: the post's next change reads it again
        }
        if (stepRead.Ok())
        {
            const InboundMessage step = ParseInboundMessage(stepRead.body);
            std::vector<Reaction> acts;
            {
                std::lock_guard lk{ _mtx };
                const auto it = std::find_if(_state.watched.begin(), _state.watched.end(), [&stepId](const Watched& x) { return x.messageId == stepId; });
                if (it == _state.watched.end())
                {
                    return; // ended meanwhile (an expiry)
                }
                acts = OwnerReactionsToAct(stepId, DiffReactions(it->reactions, step.reactions), _owner.id, _state.ownReactions);
                it->reactions = step.reactions;
                _stateDirty = true;
                if (!acts.empty())
                {
                    _lastOwnerActionMs = TeamsNowMs();
                    _threadActiveMs[root.id] = _lastOwnerActionMs;
                }
            }
            for (const Reaction& react : acts)
            {
                const ReactionAction ra = ActionForReaction(MessageKind::Step, react.emoji);
                if (ra.action != Action::Pick || ra.pick < 1 || static_cast<size_t>(ra.pick) > choices)
                {
                    continue; // a feeling, or a number the step did not list
                }
                picked = react;
                pickedIndex = static_cast<size_t>(ra.pick) - 1;
                break; // the first number decides: a step takes one pick
            }
        }
        else if (stepRead.httpStatus == 404)
        {
            // The step is gone (the owner deleted it): its watch goes too, and with it the post's new session.
            {
                std::lock_guard lk{ _mtx };
                _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&stepId](const Watched& x) { return x.messageId == stepId; }),
                                     _state.watched.end());
                _stateDirty = true;
                _wizardRepliesMs.erase(root.id);
            }
            LogNav(L"remote teams new post " + root.id + L" -> its step was deleted: the step ends");
            return;
        }
        // 2. The owner's replies under the post: a period for the pick, a folder's full path, /model <id>, a window's name.
        std::vector<InboundMessage> fresh;
        {
            GraphResult replies;
            const bool repliesRead =
                _readGet(*http, RepliesPath(config.teamId, config.channelId, root.id) + L"?$top=" + std::to_wstring(kRepliesPerRead), L"new session replies", replies) && replies.Ok();
            if (!repliesRead && !picked)
            {
                return; // nothing to act on: the post's next change reads them again
            }
            if (repliesRead)
            {
                std::lock_guard lk{ _mtx };
                fresh = NewOwnerReplies(replies.body, _owner.id, _runOwnPosts, readTo, _config.foreignMarkers);
            }
            // An emoji's pick with no replies read is applied as it is: the step's reactions were noted as read above, so a
            // return here would lose the pick for good. Only a period typed just before it is then not known.
        }
        // A reply written AFTER the emoji is for the next step (a period there is for the next pick), so it stays unread
        // here. A reaction for which Graph gave no time takes every reply of this read.
        const int64_t pickedWhenMs = picked ? (picked->atMs > 0 ? picked->atMs : INT64_MAX) : 0;
        bool keep = false; // the step goes on waiting with changed data (a period, a moved read mark): its watch keeps it
        for (const InboundMessage& m : fresh)
        {
            if (picked && m.createdMs > pickedWhenMs)
            {
                break; // oldest first: every later reply was written after the pick too
            }
            if (_isRecentOwnPost(root.id, m))
            {
                continue; // Agentmaster's own, read before its answer journaled it (a belt: its sign says so too)
            }
            {
                std::lock_guard lk{ _mtx };
                int64_t& seen = _wizardRepliesMs[root.id];
                seen = (std::max)(seen, m.createdMs); // read once: words that are for no step are not read again
                _lastOwnerActionMs = TeamsNowMs();
                _threadActiveMs[root.id] = _lastOwnerActionMs;
            }
            readTo = (std::max)(readTo, m.createdMs);
            if (data.readToMs < m.createdMs)
            {
                data.readToMs = m.createdMs;
                keep = true;
            }
            if (const DefaultPeriod* period = ParseDefaultPeriod(m.text))
            {
                // D-C16: the pick that follows is kept as this step's default for that long. Said by the done emoji on
                // the owner's own reply (no post: the step's text stays as it is).
                data.periodMs = period->ms;
                keep = true;
                _react(root.id, m.id, kEmojiDone, true);
                LogNav(L"remote teams new post " + root.id + L" -> the next pick of its " + WizardStepWord(data.step) + L" step is kept for " + std::wstring{ period->word });
                continue;
            }
            if (picked)
            {
                continue; // the emoji takes the step: words written before it are for no step (they were read once, above)
            }
            if (data.step == WizardStep::Folder)
            {
                if (const auto folder = Msg::NewThreadTypedFolder(m.text))
                {
                    _pickWizardFolder(root.id, stepId, std::move(data), *folder, readTo);
                    return;
                }
            }
            else if (data.step == WizardStep::Model)
            {
                const WizardModelReply typed = ParseWizardModelReply(m.text);
                if (typed.command && !typed.id.empty())
                {
                    _pickWizardModel(root.id, stepId, std::move(data), typed.id, typed.id, readTo);
                    return;
                }
                if (typed.command && !typed.preset.empty())
                {
                    // A preset by its "@name" (one that the step's ten lines had no place for): only a preset that the
                    // launch menu lists NOW is taken, and what launches is the menu's own target, never the typed text.
                    if (const std::optional<WizardModelChoice> preset = WizardPresetInMenu(_launchMenu().entries, typed.preset))
                    {
                        _pickWizardModel(root.id, stepId, std::move(data), preset->target, preset->label, readTo);
                        return;
                    }
                    _postToRoot(root.id, L"No preset <code>" + Msg::TgEscapeHtml(Msg::TgFirstLine(typed.preset, 60)) + L"</code> is in the launch menu: the step waits.", {});
                }
                else if (typed.command)
                {
                    // "/model" with no id, or one that cannot go onto claude's command line: why, and the step waits.
                    _postToRoot(root.id, Msg::TgEscapeHtml(typed.problem), {});
                }
            }
            else
            {
                bool ambiguous = false;
                if (const std::optional<size_t> named = MatchWizardWindowReply(m.text, data.windows, ambiguous))
                {
                    const WizardWindowChoice choice = data.windows[*named]; // copied: `data` moves into the pick
                    _pickWizardWindow(root.id, stepId, std::move(data), choice, readTo);
                    return;
                }
                if (ambiguous)
                {
                    _postToRoot(root.id, L"Two windows carry that name: react with the window's number.", {});
                }
            }
        }
        if (picked)
        {
            _react(root.id, stepId, picked->emoji, false); // consumed: the owner's emoji leaves the step
            // The owner's replies older than the pick are not prompts once the post is the session's thread.
            const int64_t pickedAtMs = (std::max)(readTo, picked->atMs);
            switch (data.step)
            {
            case WizardStep::Model:
            {
                const WizardModelChoice choice = data.models[pickedIndex]; // copied: `data` moves into the pick
                _pickWizardModel(root.id, stepId, std::move(data), choice.target, choice.label, pickedAtMs);
                break;
            }
            case WizardStep::Window:
            {
                const WizardWindowChoice choice = data.windows[pickedIndex];
                _pickWizardWindow(root.id, stepId, std::move(data), choice, pickedAtMs);
                break;
            }
            case WizardStep::Folder:
            default:
            {
                const std::wstring folder = data.folders[pickedIndex];
                _pickWizardFolder(root.id, stepId, std::move(data), folder, pickedAtMs);
                break;
            }
            }
            return;
        }
        if (keep)
        {
            _keepWizardData(stepId, data);
        }
    }

    void TeamsService::_keepWizardData(const std::wstring& stepId, const WizardData& data)
    {
        const std::wstring payload = WizardPayload(data);
        std::lock_guard lk{ _mtx };
        const auto it = std::find_if(_state.watched.begin(), _state.watched.end(), [&stepId](const Watched& x) { return x.messageId == stepId; });
        if (it != _state.watched.end() && it->payload != payload)
        {
            it->payload = payload;
            _stateDirty = true;
        }
    }

    void TeamsService::_wizardTook(const std::wstring& rootId, const std::wstring& stepId, WizardData& data, const std::wstring& value, const std::wstring& label, int64_t readToMs)
    {
        const int64_t now = TeamsNowMs();
        std::lock_guard lk{ _mtx };
        // The step's watch ends: a second pick finds nothing (the post stays in _wizardRoots: its steps never start again).
        _state.watched.erase(std::remove_if(_state.watched.begin(), _state.watched.end(), [&stepId](const Watched& x) { return x.messageId == stepId; }), _state.watched.end());
        _stateDirty = true;
        int64_t& seen = _wizardRepliesMs[rootId];
        seen = (std::max)(seen, readToMs);
        data.readToMs = (std::max)(data.readToMs, readToMs);
        if (data.periodMs > 0 && SetNewSessionDefault(_state.newSessionDefaults, data.step, value, label, now, data.periodMs))
        {
            // D-C16: the owner asked for a period before this pick. From now on the step is not asked until it ends.
            data.used.push_back(WizardDefaultUse{ data.step, DefaultOf(_state.newSessionDefaults, data.step).untilMs, true });
        }
        data.periodMs = 0; // spent: the next step's pick is kept only when its own step is asked for a period
    }

    void TeamsService::_pickWizardFolder(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const std::wstring& folder, int64_t readToMs)
    {
        // A FRESH check (Telegram's §21.17.4): a listed folder can be gone since the list was made, and a typed one may never have
        // been there. A folder that is not there, or that did not answer, is said, and the step stays for another pick.
        const FolderProbeAnswer probe = SharedFolderProber().Probe(folder, Msg::kNewThreadPickProbeWaitMs, 0);
        const std::wstring shown = L"<code>" + Msg::TgEscapeHtml(folder) + L"</code>";
        if (probe != FolderProbeAnswer::Folder)
        {
            // The step waits on. What it read (the typed path) is kept in its watch, so a restart does not read it again.
            data.readToMs = (std::max)(data.readToMs, readToMs);
            _keepWizardData(stepId, data);
            if (probe == FolderProbeAnswer::NotFolder)
            {
                _postToRoot(rootId, shown + L" is not a folder on the PC. React with another number, or reply with an existing folder's full path.", {});
                LogNav(L"remote teams new post " + rootId + L" -> not a folder: " + folder);
            }
            else
            {
                _postToRoot(rootId, Msg::NewThreadFolderNoAnswerText(shown), {});
                LogNav(L"remote teams new post " + rootId + L" -> the folder did not answer: " + folder);
            }
            return;
        }
        _wizardTook(rootId, stepId, data, folder, folder, readToMs);
        data.folder = folder;
        LogNav(L"remote teams new post " + rootId + L" -> folder picked");
        _wizardEnterModel(rootId, std::move(data));
    }

    void TeamsService::_pickWizardModel(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const std::wstring& target, const std::wstring& label, int64_t readToMs)
    {
        // Kept as a default, the settings' model is the RULE "whatever the settings name": its label must not carry the
        // name of the model the settings name today (kWizardSettingsModelDefaultLabel).
        _wizardTook(rootId, stepId, data, target, target.empty() ? std::wstring{ kWizardSettingsModelDefaultLabel } : label, readToMs);
        data.modelTarget = target;
        data.modelLabel = label;
        LogNav(L"remote teams new post " + rootId + L" -> model picked (" + (target.empty() ? std::wstring{ L"the settings' model" } : target) + L")");
        _wizardEnterWindow(rootId, std::move(data));
    }

    void TeamsService::_pickWizardWindow(const std::wstring& rootId, const std::wstring& stepId, WizardData data, const WizardWindowChoice& choice, int64_t readToMs)
    {
        // Kept as a default: the step's first line keeps the RULE (worked out anew for each post), any other line the window.
        _wizardTook(rootId, stepId, data, choice.rule ? std::wstring{} : choice.windowId, WizardWindowDefaultLabel(choice), readToMs);
        LogNav(L"remote teams new post " + rootId + L" -> window picked");
        _launchFromWizard(rootId, data, &choice);
    }

    void TeamsService::_launchFromWizard(const std::wstring& rootId, const WizardData& data, const WizardWindowChoice* window)
    {
        {
            // §15.6: the last gate before a window is asked to open a session whose first prompt is words written in Teams.
            // A post whose steps were asked while the mode still allowed them ends here, and hears why.
            bool wordsAllowed = false;
            {
                std::lock_guard lk{ _mtx };
                wordsAllowed = _config.inbound == InboundMode::All;
                if (!wordsAllowed)
                {
                    _wizardRepliesMs.erase(rootId);
                }
            }
            if (!wordsAllowed)
            {
                _postToRoot(rootId, InboundOffPostHtml(), {});
                LogNav(L"remote teams new post " + rootId + L" -> not opened: teamsInbound allows no words from Teams");
                return;
            }
        }
        if (const std::wstring why = _startBlockedWhy(); !why.empty())
        {
            // §15.12: the PC can start no session now (PowerShell 7 went away while the steps were asked): its own reason.
            _postToRoot(rootId, L"\x26A0 " + TeamsHtmlFromTelegramHtml(Msg::TgEscapeHtml(why)) + L"<br><i>Write a new post when that is fixed.</i>", {});
            LogNav(L"remote teams new post " + rootId + L" -> not opened: the PC can start no session now");
            return;
        }
        const bool canLaunch = static_cast<bool>(_hooks.launchAnswered);
        LaunchAsk launch;
        launch.rootId = rootId;
        launch.sessionId = NewSessionId();
        launch.prompt = data.prompt;
        launch.webUrl = data.webUrl;
        launch.folder = data.folder;
        launch.readToMs = data.readToMs;
        {
            std::lock_guard lk{ _mtx };
            _wizardRoots.insert(rootId);
            _wizardRepliesMs.erase(rootId);
            launch.runMs = _startedMs;
            // BEFORE the ask: the window's answer reaches the tick after the tab exists (and is live in the registry), and the
            // threads' step must not post a root of its own for the session meanwhile.
            if (canLaunch)
            {
                _launching.insert(launch.sessionId);
            }
        }
        if (!canLaunch)
        {
            return; // _startWizard asked no step on such a host: not reached
        }
        // "Opening…": the folder, the model and the window, and each default in use with its end (§15.12).
        std::vector<WizardDefaultNote> notes;
        notes.reserve(data.used.size());
        for (const WizardDefaultUse& use : data.used)
        {
            notes.push_back(WizardDefaultNote{ use.step, DateClockWord(use.untilMs), use.setNow });
        }
        _postToRoot(rootId, WizardOpeningHtml(data.folder, data.modelLabel, window ? window->name : std::wstring{}, notes), {});
        RemoteLaunchRequest req;
        req.kind = RemoteLaunchRequest::Kind::NewSession;
        req.dir = data.folder;
        req.title = Msg::NewThreadNameForMessage(data.prompt); // the tab's title: the post's first line, as Telegram names a thread
        req.newSessionId = launch.sessionId;
        req.model = data.modelTarget; // "" = the settings' model
        if (window)
        {
            // The picked window only (a window that closed since the census takes no request: said below), and the new tab
            // right after the folder's newest tab there.
            req.windowId = window->windowId;
            req.afterSessionId = window->afterSessionId;
        }
        LogNav(L"remote teams new session " + ShortId(launch.sessionId) + L" dir=" + data.folder + (data.modelTarget.empty() ? std::wstring{} : L" model=" + data.modelTarget) +
               (window ? L" window=" + window->name : std::wstring{}) + L" -> asking a window");
        const std::weak_ptr<TeamsService> self = weak_from_this();
        bool asked = false;
        try
        {
            // The answer comes exactly once for a request the engine took, from ANY thread, maybe before this returns
            // (RemoteLaunch.h RemoteLaunchReply); none comes for a request it refused (false).
            asked = _hooks.launchAnswered(req, [self, launch](const RemoteLaunchOutcome& outcome) {
                if (const auto me = self.lock())
                {
                    me->_onLaunchAnswered(launch, outcome);
                }
            });
        }
        catch (...)
        {
            // Rule #18. Recovery: taken as not asked (below): the post is answered and done.
            LogSwallowedException(L"TeamsService::_launchFromWizard (ask)");
        }
        if (!asked)
        {
            {
                std::lock_guard lk{ _mtx };
                _launching.erase(launch.sessionId);
            }
            _postToRoot(rootId,
                        window ? L"That window could not open the session (it may have closed): write a new post to try again." :
                                 L"No window could open the session: open Agentmaster at the PC, then write a new post.",
                        {});
            LogNav(L"remote teams new session " + ShortId(launch.sessionId) + L" -> no window took it");
        }
    }

    void TeamsService::_onLaunchAnswered(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome) noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _launchMtx };
                _launchAnswers.emplace_back(launch, outcome);
            }
            // Without _mtx (the leaf lock above is the only lock this thread takes): the tick's wait reads the flag, and a wake-up
            // lost to the race between its check and this store costs one tick (a second).
            _launchAnswersPending.store(true);
            _cv.notify_all();
        }
        catch (...)
        {
            // Rule #18. Recovery: the answer is lost: an opened session gets no thread in this run (its id stays in _launching)
            // and its first prompt is not queued; the session is there at the PC.
            LogSwallowedException(L"TeamsService::_onLaunchAnswered");
        }
    }

    void TeamsService::_settleLaunchAnswers(int64_t nowMs) noexcept
    {
        try
        {
            // Cleared before the take: an answer queued after it sets the flag again and wakes the next tick.
            if (!_launchAnswersPending.exchange(false))
            {
                return;
            }
            std::vector<std::pair<LaunchAsk, RemoteLaunchOutcome>> answers;
            {
                std::lock_guard lk{ _launchMtx };
                answers.swap(_launchAnswers);
            }
            for (const auto& [launch, outcome] : answers)
            {
                try
                {
                    _settleLaunchAnswer(launch, outcome, nowMs);
                }
                catch (...)
                {
                    // Rule #18. Recovery: this answer is lost (an opened session is there at the PC); the others go on.
                    LogSwallowedException(L"TeamsService::_settleLaunchAnswers (an answer)");
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the answers taken are lost; any left in the queue wait for the next answer's wake-up.
            LogSwallowedException(L"TeamsService::_settleLaunchAnswers");
        }
    }

    void TeamsService::_settleLaunchAnswer(const LaunchAsk& launch, const RemoteLaunchOutcome& outcome, int64_t nowMs)
    {
        bool thisRun = false;
        {
            std::lock_guard lk{ _mtx };
            thisRun = launch.runMs == _startedMs;
            if (thisRun)
            {
                _launching.erase(launch.sessionId);
            }
        }
        if (!thisRun)
        {
            // Asked by a run that has stopped since (the settings changed): this run's state may be another channel's, so nothing
            // is bound; an opened session gets a thread of its own like any other.
            _log(L"[teams] a launch answer came after its run ended (" + std::wstring{ RemoteLaunchResultName(outcome.result) } + L" " +
                 ShortId(launch.kind == LaunchAsk::Kind::NewPost ? launch.sessionId : outcome.sessionId) + L"): nothing bound or said");
            return;
        }
        if (launch.kind == LaunchAsk::Kind::Fork || launch.kind == LaunchAsk::Kind::NewInFolder)
        {
            _settleThreadAsk(launch, outcome); // §8: the asking thread hears how the fork or the new session went
            return;
        }
        if (launch.kind == LaunchAsk::Kind::SearchPick)
        {
            _settleSearchPick(launch, outcome); // §9.3: the Search thread hears how the resume went
            return;
        }
        if (!RemoteLaunchOpened(outcome))
        {
            _postToRoot(launch.rootId, L"The new session did not start. " + Msg::TgEscapeHtml(RemoteLaunchRefusalText(outcome)) + L" Write a new post to try again.", {});
            LogNav(L"remote teams new session " + ShortId(launch.sessionId) + L" -> " + RemoteLaunchResultName(outcome.result));
            return;
        }
        // The session the tab hosts: the id asked for (a new session takes the requester's id), the answer's when it differs.
        const std::wstring sessionId = outcome.sessionId.empty() ? launch.sessionId : outcome.sessionId;
        bool bound = false;
        {
            std::lock_guard lk{ _mtx };
            _launching.erase(sessionId);
            if (_state.threads.count(sessionId) == 0)
            {
                // The owner's post becomes the session's thread: the card replaces its words at the next pass (cardHash 0: never
                // edited) and keeps them as the first prompt; a new session has no history to replay; the replies the step read
                // (the typed folder among them) are not prompts.
                Thread t;
                t.sessionId = sessionId;
                t.rootId = launch.rootId;
                t.webUrl = launch.webUrl;
                t.createdMs = nowMs;
                t.historyDone = true;
                // §15.8: the thread's floor — nothing written up to the newest reply the step read is read as a prompt (the
                // typed folder, the step itself). A reply AT the floor is not behind it, so the floor is one millisecond later.
                t.floorMs = launch.readToMs > 0 ? launch.readToMs + 1 : 0;
                t.firstPrompt = launch.prompt;
                _state.threads[sessionId] = std::move(t);
                _stateDirty = true;
                bound = true;
            }
        }
        LogNav(L"remote teams new session " + ShortId(sessionId) + L" -> opened" + (bound ? L"; the post is its thread" : L"; it has a thread already"));
        _log(L"[teams] new session " + ShortId(sessionId) + L" opened in " + launch.folder + L" for a post of the owner");
        // The post's words are the first prompt: no status emoji (the post is the card now) and no ❌ watch.
        _queueTeamsPrompt(sessionId, launch.rootId, L"", launch.prompt);
    }
}
