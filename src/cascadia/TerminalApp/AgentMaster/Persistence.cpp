// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (vcxproj marks it NotUsing).
#include "Persistence.h"

#include "ClaudeSpawn.h" // AgentmasterStateDir, NewSessionId
#include "FleetDb.h" // SESSIONS_STORE.md: the fleet store (sessions.db) behind LoadSessionsForStartupIn and LoadSessions
#include "LaunchPresets.h" // PERSISTENCE.md §17: launch-presets.json's round trip (LaunchPresetsConfigFromJson / ...ToJson; pure, Json.h only)
#include "ProcessInspect.h" // ReadGitBranchForDir — the configured DeriveSessionTitle's Branch* techniques
#include "SidePanelPins.h" // SIDE_PANEL.md §2j: IsSidePanelPinStamp — which side panel pin stamps sessions.json writes and reads back
#include "SidePanelCardReach.h" // SIDE_PANEL.md §2t: SidePanelCardDayText / SidePanelCardDayFromText / SidePanelCardDaysFromNumber — a window record's collapsed-card count
#include "SidePanelFilters.h" // SIDE_PANEL.md §2l: SidePanelFiltersToJson / SidePanelFiltersFromJson — a window record's side panel filters
#include "SidePanelHistory.h" // SIDE_PANEL.md §2r: SidePanelHistoryScopeTokens / ParseSidePanelHistoryScopeTokens — the "Sess" scopes, stored as tokens
#include "StateBackups.h" // PERSISTENCE.md §17: the writer identity, the shadow paths, the repair's state snapshot
#include "StateCompat.h" // PERSISTENCE.md §17: the residue (unknown fields kept) and the older-writer repair

#include <windows.h>

#include <algorithm>
#include <atomic> // PERSISTENCE.md §17: the repair snapshot's background switch (a test seam)
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace
{
    using namespace Agentmaster;

    std::string Utf16ToUtf8(std::wstring_view s)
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

    std::wstring Utf8ToUtf16(const std::string& s)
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

    bool WriteAllUtf8(const std::wstring& path, std::wstring_view content)
    {
        // The single chokepoint for EVERY persistence write (sessions.json, windows/<id>.json, templates,
        // recent-dirs, open-windows, dir-colors, dir-env, layout, settings). CRASH- AND POWER-LOSS-SAFE.
        //
        // A sudden shutdown must never leave a torn / truncated / zero-length file, because the loaders
        // fail OPEN: a corrupt sessions.json deserializes to an EMPTY fleet, a corrupt windows/<id>.json to
        // an empty record -- silently discarding state the user never closed (Correctness Rule #16). A
        // truncate-in-place ofstream did exactly that on any write interrupted mid-flight. Instead:
        //   1) write the FULL bytes to a sibling temp file,
        //   2) force them to the platter (FlushFileBuffers) so a power loss can't commit the rename while
        //      the data blocks are still unwritten (which would swap in a zero/garbage file),
        //   3) ATOMICALLY swap the temp over the real file (MoveFileExW REPLACE_EXISTING | WRITE_THROUGH --
        //      on NTFS a same-directory rename is atomic, so a reader sees either the whole old file or the
        //      whole new one, never a torn mix, and the old file is left FULLY INTACT if anything fails).
        // Mirrors the engine's other atomic writers (SessionStore::AtomicWriteUtf8 /
        // TranscriptStore::WriteFileUtf8), plus the flush + WRITE_THROUGH for power-loss durability.
        //
        // A failure here = state silently NOT saved, so surface it ([persist-fail]); rare (disk full /
        // permissions / a sharing violation on the destination), so it never floods steady state.
        //
        // Agentmaster (PERSISTENCE.md "Unreadable state files"): the atomic swap keeps OUR writes whole, but it cannot
        // protect a file the loaders could not read — they fail open, so whatever this write carries may be "nothing
        // saved" standing in for a file that was locked, torn or hand-broken. The state-file guard decides first: it
        // refuses to replace a file it cannot read, and keeps a copy of one that does not parse (or that the startup
        // read could not use) before it is replaced. A refusal is a failed write like any other (it returns false),
        // so SaveSessions retries at its next notify.
        if (!Agentmaster::PrepareStateFileReplace(path))
        {
            return false; // logged by the guard ([persist-guard] ... NOT replaced); the file keeps its bytes
        }
        try
        {
            const auto bytes = Utf16ToUtf8(content);
            // Per-thread temp name: SaveSessions fires from multiple engine threads (the registry
            // observers), so two concurrent writes to the SAME file must not collide on one temp path. A
            // leftover temp from a crashed write is harmless -- its extension is never ".json", so the
            // windows/ scans (LoadWindowRecords + the Emperor reopen) skip it, and CREATE_ALWAYS reuses it.
            // Same directory as the target, so the rename is a same-volume (atomic) metadata move.
            const std::wstring tmp = path + L".tmp." + std::to_wstring(::GetCurrentThreadId());
            const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                AppendStateLog(L"hooks.log", L"[persist-fail] " + path + L" (temp open failed \x2014 state NOT saved)\n");
                return false;
            }
            DWORD wrote = 0;
            const BOOL ok = bytes.empty() ? TRUE : ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
            // Flush the data to disk BEFORE the rename. Best-effort: a flush that fails (a quirky FS) must
            // not discard an otherwise-good save -- the atomic rename below still guarantees no torn read.
            if (ok)
            {
                ::FlushFileBuffers(h);
            }
            ::CloseHandle(h);
            if (!ok || wrote != bytes.size())
            {
                AppendStateLog(L"hooks.log", L"[persist-fail] " + path + L" (write incomplete \x2014 state NOT saved)\n");
                ::DeleteFileW(tmp.c_str());
                return false;
            }
            // Atomic swap. REPLACE_EXISTING covers both "first write" and "overwrite"; WRITE_THROUGH flushes
            // the rename metadata before returning. On failure the original file is untouched (never torn).
            if (!::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            {
                AppendStateLog(L"hooks.log", L"[persist-fail] " + path + L" (atomic replace failed \x2014 state NOT saved)\n");
                ::DeleteFileW(tmp.c_str()); // don't leave the temp behind; the old file stays intact
                return false;
            }
            // The file now holds what this process wrote: stamp it, so the guard's next check is one stat until
            // someone else changes the file.
            Agentmaster::MarkStateFileSafeToReplace(path);
            return true;
        }
        catch (...)
        {
            AppendStateLog(L"hooks.log", L"[persist-fail] " + path + L" (exception \x2014 state NOT saved)\n");
            // Forensics: [persist-fail] says WHICH file was lost; this says WHAT was thrown and from
            // where. This is the Rule-#16 durability chokepoint (sessions.json / window records /
            // templates / dir-colors), so a silent loss here is exactly what must stay diagnosable.
            Agentmaster::LogSwallowedException(L"WriteAllUtf8"); // qualified: file-scope anonymous namespace
            return false;
        }
    }

    // Read a whole state file as UTF-16 for a loader; "" for a missing OR unreadable file — the loaders treat both as
    // "nothing saved", as they always have.
    //
    // Agentmaster (PERSISTENCE.md "Unreadable state files"): an empty return is indistinguishable from "the file
    // legitimately has no content", so an unreadable file reads downstream as "no sessions / no window record / default
    // settings" — and the next save then writes that emptiness back over good state (Rule #16). This used to be an
    // ifstream that returned "" without a word when the open failed (a lock) and kept a UTF-8 BOM (which then parsed as
    // the number 0). It now goes through ReadStateFileUtf8: a brief lock is retried, a BOM is dropped, a file that stays
    // unreadable is logged ([persist-read-fail]) and an exception is logged (Rule #18) — and whatever a loader then
    // saves over such a file meets the state-file guard in WriteAllUtf8, which refuses or keeps a copy first.
    //   path    - the state file.
    //   returns - its text, or "" (missing, unreadable, or empty).
    // Never throws.
    std::wstring ReadAllUtf8(const std::wstring& path)
    {
        return Agentmaster::ReadStateFileUtf8(path).text;
    }
}

namespace Agentmaster
{
    // ---- enum <-> string ----

    std::wstring ToString(SessionState s)
    {
        switch (s)
        {
        case SessionState::Running:
            return L"Running";
        case SessionState::WaitingForInput:
            return L"WaitingForInput";
        case SessionState::NeedsApproval:
            return L"NeedsApproval";
        case SessionState::Error:
            return L"Error";
        case SessionState::Done:
            return L"Done";
        case SessionState::Idle:
        default:
            return L"Idle";
        }
    }
    SessionState SessionStateFromString(std::wstring_view s)
    {
        if (s == L"Running")
            return SessionState::Running;
        if (s == L"WaitingForInput")
            return SessionState::WaitingForInput;
        if (s == L"NeedsApproval")
            return SessionState::NeedsApproval;
        if (s == L"Error")
            return SessionState::Error;
        if (s == L"Done")
            return SessionState::Done;
        return SessionState::Idle;
    }

    std::wstring ToString(AutorunnerMode m)
    {
        switch (m)
        {
        case AutorunnerMode::Full:
            return L"Full";
        case AutorunnerMode::Off:
        default:
            return L"Off";
        }
    }
    AutorunnerMode AutorunnerModeFromString(std::wstring_view s)
    {
        if (s == L"Full")
            return AutorunnerMode::Full;
        // "Off", anything unknown — and "SemiAuto", the mode removed on 2026-10-09 (see AutorunnerMode).
        // An older build's session record or cog default that asked for a confirm before each send must
        // not start sending by itself after an update, so it lands on Off (paused), never on Full.
        return AutorunnerMode::Off;
    }

    std::wstring ToString(ExplorerSort s)
    {
        switch (s)
        {
        case ExplorerSort::Oldest:
            return L"oldest";
        case ExplorerSort::MostActive:
            return L"active";
        case ExplorerSort::MostRecent:
            return L"recent"; // the turn-boundary order (SessionInfo::turnStart/EndUnixMs)
        case ExplorerSort::Alpha:
            return L"alpha";
        case ExplorerSort::ByPid:
            return L"pid";
        case ExplorerSort::Newest:
        default:
            return L"newest";
        }
    }
    ExplorerSort ExplorerSortFromString(std::wstring_view s)
    {
        if (s == L"newest")
            return ExplorerSort::Newest;
        if (s == L"oldest")
            return ExplorerSort::Oldest;
        if (s == L"active")
            return ExplorerSort::MostActive;
        if (s == L"recent")
            return ExplorerSort::MostRecent;
        if (s == L"alpha")
            return ExplorerSort::Alpha;
        if (s == L"pid")
            return ExplorerSort::ByPid;
        // A word this build does not know (a hand edit, a newer build's order) reads as the default of BOTH sorts that
        // store this token — treeSort and boardSort start on MostRecent — so an unreadable choice shows the same order a
        // fresh profile does. "newest" is matched by name above: it no longer falls through to here.
        return ExplorerSort::MostRecent;
    }

    std::wstring ToString(TabRenameCommitMode m)
    {
        switch (m)
        {
        case TabRenameCommitMode::ClickAwayOnly:
            return L"clickAway";
        case TabRenameCommitMode::ClickAwayOrEnter:
            return L"enter";
        case TabRenameCommitMode::ClickAwayOrShiftEnter:
        default:
            return L"shiftEnter";
        }
    }
    TabRenameCommitMode TabRenameCommitModeFromString(std::wstring_view s)
    {
        if (s == L"clickAway")
            return TabRenameCommitMode::ClickAwayOnly;
        if (s == L"enter")
            return TabRenameCommitMode::ClickAwayOrEnter;
        return TabRenameCommitMode::ClickAwayOrShiftEnter;
    }

    std::wstring ToString(FavoriteIcon i)
    {
        switch (i)
        {
        case FavoriteIcon::Star:
            return L"star";
        case FavoriteIcon::Crown:
        default:
            return L"crown";
        }
    }
    FavoriteIcon FavoriteIconFromString(std::wstring_view s)
    {
        if (s == L"star")
            return FavoriteIcon::Star;
        return FavoriteIcon::Crown; // default + unknown token -> Crown (the prior behavior)
    }

    std::wstring ToString(TabColorMode m)
    {
        switch (m)
        {
        case TabColorMode::Individual:
            return L"individual";
        case TabColorMode::InferredWorkingDirectory:
            return L"inferredWorkingDirectory";
        case TabColorMode::NoColor:
            return L"noColor";
        case TabColorMode::WorkingDirectory:
        default:
            return L"workingDirectory";
        }
    }
    std::wstring ToString(SessionDbMode m)
    {
        switch (m)
        {
        case SessionDbMode::Shadow:
            return L"shadow";
        case SessionDbMode::On:
            return L"on";
        case SessionDbMode::Off:
        default:
            return L"off";
        }
    }
    SessionDbMode SessionDbModeFromString(std::wstring_view s)
    {
        if (s == L"shadow")
            return SessionDbMode::Shadow;
        if (s == L"on")
            return SessionDbMode::On;
        return SessionDbMode::Off; // default + unknown token -> no service (the prior behavior)
    }
    TabColorMode TabColorModeFromString(std::wstring_view s)
    {
        if (s == L"individual")
            return TabColorMode::Individual;
        if (s == L"inferredWorkingDirectory")
            return TabColorMode::InferredWorkingDirectory;
        if (s == L"noColor")
            return TabColorMode::NoColor;
        return TabColorMode::WorkingDirectory; // default + unknown token -> the prior (per-dir) behavior
    }

    std::wstring ToString(TabTitleNaming n)
    {
        switch (n)
        {
        case TabTitleNaming::FolderName:
            return L"folderName";
        case TabTitleNaming::TwoFolders:
            return L"twoFolders";
        case TabTitleNaming::Capitals:
            return L"capitals";
        case TabTitleNaming::Branch:
            return L"branch";
        case TabTitleNaming::BranchFolder:
            return L"branchFolder";
        case TabTitleNaming::BranchTwoFolders:
            return L"branchTwoFolders";
        case TabTitleNaming::LastWord:
        default:
            return L"lastWord";
        }
    }
    TabTitleNaming TabTitleNamingFromString(std::wstring_view s)
    {
        if (s == L"folderName")
            return TabTitleNaming::FolderName;
        if (s == L"twoFolders")
            return TabTitleNaming::TwoFolders;
        if (s == L"capitals")
            return TabTitleNaming::Capitals;
        if (s == L"branch")
            return TabTitleNaming::Branch;
        if (s == L"branchFolder")
            return TabTitleNaming::BranchFolder;
        if (s == L"branchTwoFolders")
            return TabTitleNaming::BranchTwoFolders;
        return TabTitleNaming::LastWord; // default + unknown token -> the default technique
    }

    bool TitleNamingUsesBranch(TabTitleNaming n)
    {
        return n == TabTitleNaming::Branch || n == TabTitleNaming::BranchFolder || n == TabTitleNaming::BranchTwoFolders;
    }

    std::wstring ToString(TabTitleCase c)
    {
        switch (c)
        {
        case TabTitleCase::Lower:
            return L"lower";
        case TabTitleCase::Upper:
            return L"upper";
        case TabTitleCase::Default:
        default:
            return L"default";
        }
    }
    TabTitleCase TabTitleCaseFromString(std::wstring_view s)
    {
        if (s == L"lower")
            return TabTitleCase::Lower;
        if (s == L"upper")
            return TabTitleCase::Upper;
        return TabTitleCase::Default; // default + unknown token -> keep the derived casing
    }

    // Agentmaster (tab sizing): the tab-width-mode token. Equal / TitleLength / Compact reuse Windows
    // Terminal's own settings.json words for the same modes (equal / titleLength / compact), so a user
    // who knows one file reads the other; "terminal" is ours (= follow Terminal's setting).
    // Parameters: m - the mode. Returns: its stable lowercase-camel token.
    // Throws: std::bad_alloc only (building the returned string).
    std::wstring ToString(TabStripWidthMode m)
    {
        switch (m)
        {
        case TabStripWidthMode::Equal:
            return L"equal";
        case TabStripWidthMode::TitleLength:
            return L"titleLength";
        case TabStripWidthMode::Compact:
            return L"compact";
        case TabStripWidthMode::Terminal:
        default:
            return L"terminal";
        }
    }
    // Parameters: s - a stored token. Returns: its mode; an unknown/absent token -> Terminal (follow
    // Windows Terminal's own setting — the pre-setting behavior). Never throws.
    TabStripWidthMode TabStripWidthModeFromString(std::wstring_view s)
    {
        if (s == L"equal")
            return TabStripWidthMode::Equal;
        if (s == L"titleLength")
            return TabStripWidthMode::TitleLength;
        if (s == L"compact")
            return TabStripWidthMode::Compact;
        return TabStripWidthMode::Terminal;
    }

    // Agentmaster (tab sizing): the tab-title font-weight token.
    // Parameters: w - the weight. Returns: its stable token.
    // Throws: std::bad_alloc only (building the returned string).
    std::wstring ToString(TabTitleFontWeight w)
    {
        switch (w)
        {
        case TabTitleFontWeight::SemiBold:
            return L"semiBold";
        case TabTitleFontWeight::Bold:
            return L"bold";
        case TabTitleFontWeight::Normal:
        default:
            return L"normal";
        }
    }
    // Parameters: s - a stored token. Returns: its weight; an unknown/absent token -> Normal (the
    // inherited weight — the pre-setting look). Never throws.
    TabTitleFontWeight TabTitleFontWeightFromString(std::wstring_view s)
    {
        if (s == L"semiBold")
            return TabTitleFontWeight::SemiBold;
        if (s == L"bold")
            return TabTitleFontWeight::Bold;
        return TabTitleFontWeight::Normal;
    }

    std::wstring ToString(PromptStatus s)
    {
        switch (s)
        {
        case PromptStatus::Sent:
            return L"Sent";
        case PromptStatus::Held:
            return L"Held";
        case PromptStatus::Skipped:
            return L"Skipped";
        case PromptStatus::Failed:
            return L"Failed";
        case PromptStatus::Pending:
        default:
            return L"Pending";
        }
    }
    PromptStatus PromptStatusFromString(std::wstring_view s)
    {
        if (s == L"Sent")
            return PromptStatus::Sent;
        if (s == L"Held")
            return PromptStatus::Held;
        if (s == L"Skipped")
            return PromptStatus::Skipped;
        if (s == L"Failed")
            return PromptStatus::Failed;
        return PromptStatus::Pending;
    }

    std::wstring ToString(PromptGate g)
    {
        switch (g)
        {
        case PromptGate::AfterDelay:
            return L"AfterDelay";
        case PromptGate::Manual:
            return L"Manual";
        case PromptGate::OnTurnComplete:
        default:
            return L"OnTurnComplete";
        }
    }
    PromptGate PromptGateFromString(std::wstring_view s)
    {
        if (s == L"AfterDelay")
            return PromptGate::AfterDelay;
        if (s == L"Manual")
            return PromptGate::Manual;
        return PromptGate::OnTurnComplete;
    }

    std::wstring ToString(PromptOrigin o)
    {
        // "Autorun" (was "Flight" before the Auto Testing rename); PromptOriginFromString maps any
        // non-"Typed" value — including a pre-rename "Flight" — back to Autorun, so old files still read.
        return o == PromptOrigin::Typed ? L"Typed" : L"Autorun";
    }
    PromptOrigin PromptOriginFromString(std::wstring_view s)
    {
        return s == L"Typed" ? PromptOrigin::Typed : PromptOrigin::Autorun;
    }

    // ---- struct <-> json ----

    json::Value ToJson(const QueuedPrompt& p)
    {
        auto o = json::Value::MkObj();
        o.Set(L"id", json::Value::MkStr(p.id));
        o.Set(L"label", json::Value::MkStr(p.label));
        o.Set(L"text", json::Value::MkStr(p.text));
        o.Set(L"status", json::Value::MkStr(ToString(p.status)));
        o.Set(L"gate", json::Value::MkStr(ToString(p.gate)));
        o.Set(L"delayMs", json::Value::MkNum(p.delayMs));
        o.Set(L"guardPattern", json::Value::MkStr(p.guardPattern));
        if (p.dependsOn)
        {
            o.Set(L"dependsOn", json::Value::MkStr(*p.dependsOn));
        }
        o.Set(L"attempts", json::Value::MkNum(p.attempts));
        o.Set(L"maxAttempts", json::Value::MkNum(p.maxAttempts));
        o.Set(L"sentAtUnixMs", json::Value::MkNum(static_cast<double>(p.sentAtUnixMs)));
        o.Set(L"origin", json::Value::MkStr(ToString(p.origin)));
        // Agentmaster (MESSAGING.md §7.1): where a remote prompt came from ("telegram:<message id>");
        // omitted for every other prompt, so a sessions.json with no remote prompt is byte-unchanged.
        if (!p.remoteSource.empty())
        {
            o.Set(L"remoteSource", json::Value::MkStr(p.remoteSource));
        }
        // Agentmaster (MESSAGING.md §21.44): when a remote prompt went into the queue of a busy session; omitted at 0 (every
        // prompt that did not wait, every prompt that is not remote), so a sessions.json without one is byte-unchanged.
        if (p.remoteQueuedBusyUnixMs > 0)
        {
            o.Set(L"remoteQueuedBusyUnixMs", json::Value::MkNum(static_cast<double>(p.remoteQueuedBusyUnixMs)));
        }
        // Agentmaster (MESSAGING.md §21.57): the topic the remote prompt was written in, the messages a merged one came from, and
        // the left-over mark. Each is omitted at its default, so a sessions.json that has none is byte-unchanged.
        if (p.remoteThreadId > 0)
        {
            o.Set(L"remoteThreadId", json::Value::MkNum(static_cast<double>(p.remoteThreadId)));
        }
        if (!p.remoteParts.empty())
        {
            auto parts = json::Value::MkArr();
            for (const auto& part : p.remoteParts)
            {
                auto po = json::Value::MkObj();
                po.Set(L"messageId", json::Value::MkNum(static_cast<double>(part.messageId)));
                po.Set(L"text", json::Value::MkStr(part.text));
                if (part.linked)
                {
                    po.Set(L"linked", json::Value::MkBool(true)); // §21.69: a file sent as a reply; omitted for a merged message
                }
                parts.Push(std::move(po));
            }
            o.Set(L"remoteParts", std::move(parts));
        }
        if (p.remoteLeftOver)
        {
            o.Set(L"remoteLeftOver", json::Value::MkBool(true));
        }
        return o;
    }

    QueuedPrompt PromptFromJson(const json::Value& v)
    {
        QueuedPrompt p;
        p.id = v.StrAt(L"id");
        p.label = v.StrAt(L"label");
        p.text = v.StrAt(L"text");
        p.status = PromptStatusFromString(v.StrAt(L"status", L"Pending"));
        p.gate = PromptGateFromString(v.StrAt(L"gate", L"OnTurnComplete"));
        p.delayMs = v.U32At(L"delayMs");
        p.guardPattern = v.StrAt(L"guardPattern");
        if (const auto* d = v.Find(L"dependsOn"); d && d->type == json::Value::Type::Str)
        {
            p.dependsOn = d->str;
        }
        p.attempts = v.U32At(L"attempts");
        p.maxAttempts = v.U32At(L"maxAttempts", 1);
        p.sentAtUnixMs = v.I64At(L"sentAtUnixMs");
        p.origin = PromptOriginFromString(v.StrAt(L"origin", L"Autorun"));
        p.remoteSource = v.StrAt(L"remoteSource"); // MESSAGING.md §7.1: absent => "" (not a remote prompt)
        // MESSAGING.md §21.44: absent (an older file, or a prompt that never waited) => 0. A negative value (a hand-edited
        // file) reads as 0 too: the mirror's test is "> 0", and a stray number must not post a "sent from the queue" line.
        p.remoteQueuedBusyUnixMs = (std::max)(int64_t{ 0 }, v.I64At(L"remoteQueuedBusyUnixMs"));
        // MESSAGING.md §21.57: absent (an older file, a prompt that is not remote) => 0 / no parts / not left over. A negative
        // thread (a hand-edited file) reads as unknown, and a part without text is dropped: it would put an empty line into the
        // merged prompt.
        p.remoteThreadId = (std::max)(int64_t{ 0 }, v.I64At(L"remoteThreadId"));
        if (const auto* parts = v.Find(L"remoteParts"); parts && parts->type == json::Value::Type::Arr)
        {
            for (const auto& po : parts->arr)
            {
                if (po.type != json::Value::Type::Obj)
                {
                    continue;
                }
                RemotePromptPart part;
                part.messageId = (std::max)(int64_t{ 0 }, po.I64At(L"messageId"));
                part.text = po.StrAt(L"text");
                part.linked = po.BoolAt(L"linked", false); // §21.69: absent (an older file, a merged message) => a message of its own
                if (!part.text.empty())
                {
                    p.remoteParts.push_back(std::move(part));
                }
            }
        }
        p.remoteLeftOver = v.BoolAt(L"remoteLeftOver", false);
        // `echoed` is transient (not persisted): a reloaded Sent prompt's echo already happened in
        // a past run (or never will) — so mark it CONSUMED on load (DELIVERY.md RC3). Left false,
        // every restored Sent prompt read as an in-flight, un-acknowledged send: the Enter-retry
        // watchdog armed on the reopen re-observe, blind-pressed 3 Enters into each restored box
        // (same-millisecond multi-session press-storms in the live log), then marked the prompt
        // Failed and PAUSED the autorunner the reopen had just re-armed. The recency window only
        // ever stopped it from matching a fresh message; the watchdog had no guard at all.
        p.echoed = (p.status == PromptStatus::Sent);
        return p;
    }

    json::Value ToJson(const AutorunnerState& a)
    {
        auto o = json::Value::MkObj();
        o.Set(L"mode", json::Value::MkStr(ToString(a.mode)));
        o.Set(L"throttleMs", json::Value::MkNum(a.throttleMs));
        o.Set(L"stopOnError", json::Value::MkBool(a.stopOnError));
        o.Set(L"pauseOnHumanInput", json::Value::MkBool(a.pauseOnHumanInput));
        o.Set(L"maxAutoSends", json::Value::MkNum(a.maxAutoSends));
        auto approval = json::Value::MkObj();
        approval.Set(L"pauseForHuman", json::Value::MkBool(a.approval.pauseForHuman));
        auto tools = json::Value::MkArr();
        for (const auto& t : a.approval.autoApproveTools)
        {
            tools.Push(json::Value::MkStr(t));
        }
        approval.Set(L"autoApproveTools", std::move(tools));
        o.Set(L"approval", std::move(approval));
        // Agentmaster (the INTERRUPT HOLD is part of the persisted mode, 2026-10-26 — DELIVERY.md §14): a session parked
        // by an Esc ("Paused → Auto on your next message") saves the mode it will resume and the interrupt marker's
        // stamp, the resume anchor, so a restart neither forgets the resume (the session would stay Paused for good) nor
        // turns it into a plain Auto (the runner would send into the session the user had just stopped). Written only
        // while a hold is active, so every record without one — almost all — is byte-unchanged.
        if (InterruptHoldActive(a))
        {
            o.Set(L"interruptHeldMode", json::Value::MkStr(ToString(a.interruptHeldMode)));
            o.Set(L"interruptHeldUnixMs", json::Value::MkNum(static_cast<double>(a.interruptHeldUnixMs)));
        }
        // Agentmaster (DELIVERY.md §22): the two pauses the engine makes on its own, saved for the same reason and only while
        // they stand. The ERROR HOLD: an app restart cuts running turns off, so the pause and the recovery that ends it are
        // often in two different runs — forgotten, the session worked again and its queue never did. The pause after an
        // UNDELIVERED prompt: nothing gives it back after a restart, but the user must still be told why the runner is Paused.
        if (ErrorHoldActive(a))
        {
            o.Set(L"stopOnErrorPausedMode", json::Value::MkStr(ToString(a.stopOnErrorPausedMode)));
            o.Set(L"stopOnErrorPausedEpisodeMs", json::Value::MkNum(static_cast<double>(a.stopOnErrorPausedEpisodeMs)));
        }
        if (WhyRunnerPaused(a) == RunnerPauseCause::Undelivered)
        {
            o.Set(L"undeliveredPausedMode", json::Value::MkStr(ToString(a.undeliveredPausedMode)));
            o.Set(L"undeliveredPausedPromptId", json::Value::MkStr(a.undeliveredPausedPromptId));
        }
        return o;
    }

    AutorunnerState AutorunnerFromJson(const json::Value& v)
    {
        AutorunnerState a;
        a.mode = AutorunnerModeFromString(v.StrAt(L"mode", L"Off"));
        a.throttleMs = v.U32At(L"throttleMs", 500);
        a.stopOnError = v.BoolAt(L"stopOnError", true);
        a.pauseOnHumanInput = v.BoolAt(L"pauseOnHumanInput", true);
        a.maxAutoSends = v.U32At(L"maxAutoSends", 100);
        // The interrupt hold (written by ToJson above only while active; absent in every other record). Kept only when
        // it is coherent — a hold means the mode is Off, a held mode other than Off, and a stamped marker (an unstamped
        // one could never be told from a replayed old line, which TakeInterruptHold refuses for the same reason) — so a
        // hand-edited or half-written record can never resume a mode the user did not choose.
        a.interruptHeldMode = AutorunnerModeFromString(v.StrAt(L"interruptHeldMode", L"Off"));
        a.interruptHeldUnixMs = v.I64At(L"interruptHeldUnixMs");
        if (!InterruptHoldActive(a) || a.interruptHeldUnixMs <= 0)
        {
            ClearInterruptHold(a);
        }
        // The error hold and the pause after an undelivered prompt (DELIVERY.md §22), by the same rule: kept only under a
        // Paused mode that nothing before them explains, so a hand-edited record can never hold two reasons at once. ⚠ After
        // the interrupt hold's check: ClearInterruptHold forgets these too. Every key is looked up before anything is
        // decided — a key the loader never asks for would be carried along as unknown (PERSISTENCE.md §17).
        const AutorunnerMode errorPaused = AutorunnerModeFromString(v.StrAt(L"stopOnErrorPausedMode", L"Off"));
        const int64_t errorEpisodeMs = v.I64At(L"stopOnErrorPausedEpisodeMs");
        const AutorunnerMode undeliveredPaused = AutorunnerModeFromString(v.StrAt(L"undeliveredPausedMode", L"Off"));
        const std::wstring undeliveredPromptId = v.StrAt(L"undeliveredPausedPromptId");
        if (a.mode == AutorunnerMode::Off && WhyRunnerPaused(a) == RunnerPauseCause::None)
        {
            if (errorPaused != AutorunnerMode::Off)
            {
                a.stopOnErrorPausedMode = errorPaused;
                a.stopOnErrorPausedEpisodeMs = errorEpisodeMs;
            }
            else if (undeliveredPaused != AutorunnerMode::Off)
            {
                a.undeliveredPausedMode = undeliveredPaused;
                a.undeliveredPausedPromptId = undeliveredPromptId;
            }
        }
        if (const auto* ap = v.Find(L"approval"); ap && ap->type == json::Value::Type::Obj)
        {
            a.approval.pauseForHuman = ap->BoolAt(L"pauseForHuman", true);
            if (const auto* tools = ap->Find(L"autoApproveTools"); tools && tools->type == json::Value::Type::Arr)
            {
                for (const auto& t : tools->arr)
                {
                    a.approval.autoApproveTools.push_back(t.AsStr());
                }
            }
        }
        return a;
    }

    json::Value ToJson(const SessionInfo& s)
    {
        auto o = json::Value::MkObj();
        o.Set(L"id", json::Value::MkStr(s.id));
        o.Set(L"title", json::Value::MkStr(s.title));
        o.Set(L"workingDir", json::Value::MkStr(s.workingDir));
        o.Set(L"branch", json::Value::MkStr(s.branch));
        // Agentmaster (tab color modes): the session's OWN color (Individual mode) + the inferred
        // working dir (InferredWorkingDirectory mode) — both PERSISTED so a reopened session wears
        // the same color immediately (per-session permanence / no cwd->inferred color flip). Both
        // omitted when empty (the default + every pre-feature record), so an untouched
        // sessions.json is byte-unchanged.
        if (!s.tabColorHex.empty())
        {
            o.Set(L"tabColorHex", json::Value::MkStr(s.tabColorHex));
        }
        if (!s.inferredWorkingDir.empty())
        {
            o.Set(L"inferredWorkingDir", json::Value::MkStr(s.inferredWorkingDir));
        }
        o.Set(L"state", json::Value::MkStr(ToString(s.state)));
        o.Set(L"lastActivityUnixMs", json::Value::MkNum(static_cast<double>(s.lastActivityUnixMs)));
        // Agentmaster (MESSAGING.md §21.25): the session's CREATION stamp (SessionInfo::createdUnixMs), PERSISTED so a dormant
        // restored tab still knows how new it is. Omitted while 0 (every record from before the stamp), so an untouched
        // sessions.json is byte-unchanged.
        if (s.createdUnixMs != 0)
        {
            o.Set(L"createdUnixMs", json::Value::MkNum(static_cast<double>(s.createdUnixMs)));
        }
        // Agentmaster (AI_TITLES.md): the AI-title mark — the title the launch derived, while the session waits for its first
        // real prompt to be named (SessionInfo::aiTitlePendingFrom). Omitted while empty: every record but a handful of brand-new
        // sessions, so an untouched sessions.json is byte-unchanged.
        if (!s.aiTitlePendingFrom.empty())
        {
            o.Set(L"aiTitlePendingFrom", json::Value::MkStr(s.aiTitlePendingFrom));
        }
        // Agentmaster (MOST RECENT sort): the two turn-boundary stamps (SessionInfo::turnStart/EndUnixMs),
        // PERSISTED so a dormant restored session keeps its place in the order before any hook/survey
        // refreshes it. Omitted while 0 (no turn evidence — the default + every pre-feature record), so
        // an untouched sessions.json is byte-unchanged.
        if (s.turnStartUnixMs != 0)
        {
            o.Set(L"turnStartUnixMs", json::Value::MkNum(static_cast<double>(s.turnStartUnixMs)));
        }
        if (s.turnEndUnixMs != 0)
        {
            o.Set(L"turnEndUnixMs", json::Value::MkNum(static_cast<double>(s.turnEndUnixMs)));
        }
        // Agentmaster (MOST RECENT sort — the needs-approval edges, SessionInfo::needsApprovalEdgeUnixMs): the third instant the
        // order reads, PERSISTED with the turn stamps for the same reason (a dormant restored session keeps its place). Omitted
        // while 0 (a session never seen asking — every record from before the stamp), so an untouched record is byte-unchanged
        // and the fleet store's load keeps its fast path (the stored record equals its round trip).
        if (s.needsApprovalEdgeUnixMs != 0)
        {
            o.Set(L"needsApprovalEdgeUnixMs", json::Value::MkNum(static_cast<double>(s.needsApprovalEdgeUnixMs)));
        }
        o.Set(L"external", json::Value::MkBool(s.external));
        // Agentmaster (MESSAGING.md §5.3): the PIN (never idle). Omitted when false, so an all-normal
        // sessions.json is byte-unchanged.
        if (s.pinned)
        {
            o.Set(L"pinned", json::Value::MkBool(true));
        }
        // Agentmaster (SIDE_PANEL.md §2j): the side panel's PIN TO TOP stamp (SessionInfo::sidePanelPinnedAtUnixMs) — a separate
        // key from the "never idle" pin above, which it never implies. Omitted while the card is not pinned (every session
        // until the user pins one), so an untouched sessions.json is byte-unchanged. Not on the repair's volatile list: only
        // the user's Unpin clears it, so a key absent on every record of an older writer's file proves that writer dropped it.
        if (IsSidePanelPinStamp(s.sidePanelPinnedAtUnixMs))
        {
            o.Set(L"sidePanelPinnedAtUnixMs", json::Value::MkNum(static_cast<double>(s.sidePanelPinnedAtUnixMs)));
        }
        // Agentmaster (crash/restore fidelity — Rule #16): persist the question-guard flag so a crash
        // while the agent was WaitingForInput on a clarifying question can't drop the guard on reopen
        // (else a queued prompt would auto-ANSWER the question). Omitted when false (the common case), so
        // an all-normal sessions.json is byte-unchanged; restored only alongside a preserved needs-you
        // state (RestoredQuestionFlag). See SessionInfo::lastMessageWasQuestion.
        if (s.lastMessageWasQuestion)
        {
            o.Set(L"lastMessageWasQuestion", json::Value::MkBool(true));
        }
        // Codex managed-session support: persist the agent kind + the rollout resume target. Both
        // are omitted when default (Claude / empty), so an all-Claude sessions.json is byte-unchanged.
        if (s.kind == AgentKind::Codex)
        {
            o.Set(L"kind", json::Value::MkStr(L"Codex"));
        }
        if (!s.codexSessionId.empty())
        {
            o.Set(L"codexSessionId", json::Value::MkStr(s.codexSessionId));
        }
        // Agentmaster (never-messaged fork restore — SessionModels.h SessionInfo::forkParentId): the
        // fork SOURCE id. A fork writes its OWN transcript only on its first turn, so a fork that was
        // never messaged has none — persisting the source lets _LaunchClaudeSession re-fork from it
        // (into the same id) on restore instead of minting a fresh empty conversation. Omitted when
        // empty (a non-fork, or a fork that already has its own conversation), so a sessions.json with
        // no pending forks is byte-unchanged.
        if (!s.forkParentId.empty())
        {
            o.Set(L"forkParentId", json::Value::MkStr(s.forkParentId));
        }
        // Agentmaster (HOOKS.md "Interrupted turns" — SessionModels.h SessionInfo::stopForkedTurn): the "Fork
        // interrupted" answer, so a fork that has not been stopped yet (a background tab never visited, an app
        // closed before the Esc) is stopped at its next start too. Omitted when false (every other session).
        if (s.stopForkedTurn)
        {
            o.Set(L"stopForkedTurn", json::Value::MkBool(true));
        }
        // Agentmaster (PERSISTENCE.md §14 "A busy session no run started" — SessionModels.h SessionInfo::busyAtAppRestart): the
        // session was busy when Agentmaster last went down and no claude has run it since, so the next start's restore wake still
        // starts it although its state saves as the normalized Idle. Written only while it is set AND the session is not started
        // (a claude that runs it spends the mark; the second test guards a start the registry did not see), and omitted
        // otherwise, so every other record is byte-unchanged.
        if (s.busyAtAppRestart && !s.started)
        {
            o.Set(L"busyAtAppRestart", json::Value::MkBool(true));
        }
        // Agentmaster (the summary's conversation chain — SessionModels.h SessionInfo::continuedFromId):
        // the session this one continues when Agentmaster SAW it happen (a /clear in the same tab, a
        // /handover origin) — no transcript records it, so this record is the only durable copy, and the
        // summary of a reopened session needs it to list its history. Omitted when empty, so a
        // sessions.json without such sessions is byte-unchanged.
        if (!s.continuedFromId.empty())
        {
            o.Set(L"continuedFromId", json::Value::MkStr(s.continuedFromId));
            o.Set(L"continuedVia", json::Value::MkStr(s.continuedVia));
        }
        // Agentmaster (PENDING_INPUT.md §5 — persist the unsent draft): the input-box draft trio, so
        // an unsent message SURVIVES an Agentmaster restart/crash as a staleness-labeled MEMORY (claude
        // itself never restores its input box — this record is the only durable copy). The observation
        // stamp is what keeps the display honest ("last seen <ago>"); the paste refs name the
        // content-anchored paste-cache file(s) behind any "[Pasted text …]" placeholder. All omitted
        // when there is no draft, so a draft-free sessions.json is byte-unchanged.
        if (!s.pendingInput.empty())
        {
            o.Set(L"pendingInput", json::Value::MkStr(s.pendingInput));
            o.Set(L"pendingInputUnixMs", json::Value::MkNum(static_cast<double>(s.pendingInputUnixMs)));
            if (!s.pendingPasteRefs.empty())
            {
                o.Set(L"pendingPasteRefs", json::Value::MkStr(s.pendingPasteRefs));
            }
        }
        auto q = json::Value::MkArr();
        for (const auto& p : s.queue)
        {
            // Agentmaster (MESSAGING.md §21.65): a voice note whose words are still being transcribed is left out of EVERY save —
            // this one function feeds both the fleet store's rows (FleetSplitRows) and sessions.json. Its transcription lives only
            // in this process (the Telegram service's voice job), so a copy on disk could never be filled after a crash or a
            // restart: it would sit Pending with no words, and the scheduler holds the queue behind it. Left out, a restart loses
            // the note exactly as before §21.65, and the store sees the prompt only once its words are in (the fill clears the flag
            // and the next write records it like any other prompt).
            if (p.remoteTranscribing)
            {
                continue;
            }
            q.Push(ToJson(p));
        }
        o.Set(L"queue", std::move(q));
        o.Set(L"autorunner", ToJson(s.autorunner));
        return o;
    }

    SessionInfo SessionFromJson(const json::Value& v)
    {
        SessionInfo s;
        s.id = v.StrAt(L"id");
        s.title = v.StrAt(L"title");
        s.workingDir = v.StrAt(L"workingDir");
        s.branch = v.StrAt(L"branch");
        s.tabColorHex = v.StrAt(L"tabColorHex"); // PERSISTED (tab color modes): the session's own color; absent => "" (none dealt)
        s.inferredWorkingDir = v.StrAt(L"inferredWorkingDir"); // PERSISTED (tab color modes): the inferred workdir cache; absent => "" (not inferred yet)
        s.state = SessionStateFromString(v.StrAt(L"state", L"Idle"));
        s.lastActivityUnixMs = v.I64At(L"lastActivityUnixMs");
        s.createdUnixMs = v.I64At(L"createdUnixMs"); // PERSISTED (MESSAGING.md §21.25): absent => 0 (created before the stamp; readers fall back)
        s.aiTitlePendingFrom = v.StrAt(L"aiTitlePendingFrom"); // PERSISTED (AI_TITLES.md): absent => "" (no AI title owed)
        s.turnStartUnixMs = v.I64At(L"turnStartUnixMs"); // PERSISTED (MOST RECENT sort): absent => 0 (no turn evidence; the sort falls back to the decay anchor)
        s.turnEndUnixMs = v.I64At(L"turnEndUnixMs"); // ditto — the assistant's last turn END
        s.needsApprovalEdgeUnixMs = v.I64At(L"needsApprovalEdgeUnixMs"); // ditto — the last time it started asking for an approval or was answered (absent => 0: never seen asking)
        s.external = v.BoolAt(L"external", false);
        s.pinned = v.BoolAt(L"pinned", false); // PERSISTED (MESSAGING.md §5.3): absent => not pinned
        {
            // PERSISTED (SIDE_PANEL.md §2j): the side panel's PIN TO TOP stamp; absent => 0 (not pinned). A zero or negative value
            // (a hand edit) reads as not pinned, so no card can sort as pinned without a real stamp.
            const int64_t pinnedAt = v.I64At(L"sidePanelPinnedAtUnixMs");
            s.sidePanelPinnedAtUnixMs = IsSidePanelPinStamp(pinnedAt) ? pinnedAt : 0;
        }
        s.lastMessageWasQuestion = v.BoolAt(L"lastMessageWasQuestion", false); // PERSISTED (Rule #16): absent => false (back-compat + the common case)
        s.kind = (v.StrAt(L"kind", L"Claude") == L"Codex") ? AgentKind::Codex : AgentKind::Claude; // absent => Claude (back-compat)
        s.codexSessionId = v.StrAt(L"codexSessionId");
        s.forkParentId = v.StrAt(L"forkParentId"); // PERSISTED: the fork SOURCE, for re-forking a never-messaged fork on restore (absent => "")
        s.stopForkedTurn = v.BoolAt(L"stopForkedTurn"); // PERSISTED (HOOKS.md "Interrupted turns"): the "Fork interrupted" answer, re-armed at the next start (absent => false)
        s.busyAtAppRestart = v.BoolAt(L"busyAtAppRestart"); // PERSISTED (PERSISTENCE.md §14): busy when Agentmaster last went down, no claude since — the app start's load folds it back in (absent => false)
        s.continuedFromId = v.StrAt(L"continuedFromId"); // PERSISTED (the summary's conversation chain): the /clear predecessor or /handover origin Agentmaster recorded (absent => "")
        s.continuedVia = v.StrAt(L"continuedVia"); // how it continued: "clear" | "handover" (absent => "")
        s.pendingInput = v.StrAt(L"pendingInput"); // PERSISTED (PENDING_INPUT.md §5): the unsent input-box draft memory (absent => "")
        s.pendingInputUnixMs = v.I64At(L"pendingInputUnixMs"); // when it was last actually observed (absent => 0)
        s.pendingPasteRefs = v.StrAt(L"pendingPasteRefs"); // the paste-cache resolver's annotation (absent => "")
        if (const auto* q = v.Find(L"queue"); q && q->type == json::Value::Type::Arr)
        {
            for (const auto& pv : q->arr)
            {
                s.queue.push_back(PromptFromJson(pv));
            }
        }
        // MIGRATION: the per-session block was renamed "autopilot" -> "autorunner" (Autopilot ->
        // Tests Autorunner). Read the old key when the new one is absent so a pre-rename sessions.json
        // keeps each session's mode + backstops.
        const auto* a = v.Find(L"autorunner");
        if (!a)
        {
            a = v.Find(L"autopilot");
        }
        if (a && a->type == json::Value::Type::Obj)
        {
            s.autorunner = AutorunnerFromJson(*a);
        }
        return s;
    }

    json::Value ToJson(const PlanTemplate& t)
    {
        auto o = json::Value::MkObj();
        o.Set(L"name", json::Value::MkStr(t.name));
        auto ps = json::Value::MkArr();
        for (const auto& p : t.prompts)
        {
            ps.Push(ToJson(p));
        }
        o.Set(L"prompts", std::move(ps));
        return o;
    }

    PlanTemplate TemplateFromJson(const json::Value& v)
    {
        PlanTemplate t;
        t.name = v.StrAt(L"name");
        if (const auto* ps = v.Find(L"prompts"); ps && ps->type == json::Value::Type::Arr)
        {
            for (const auto& pv : ps->arr)
            {
                t.prompts.push_back(PromptFromJson(pv));
            }
        }
        return t;
    }

    json::Value ToJson(const AppSettings& s)
    {
        auto o = json::Value::MkObj();
        o.Set(L"skipPermissions", json::Value::MkBool(s.skipPermissions));
        o.Set(L"shimSkipPermissions", json::Value::MkBool(s.shimSkipPermissions));
        o.Set(L"powerShell7Path", json::Value::MkStr(s.powerShell7Path));
        o.Set(L"powerShell7AskAtStart", json::Value::MkBool(s.powerShell7AskAtStart));
        o.Set(L"trustWorkspaceOnLaunch", json::Value::MkBool(s.trustWorkspaceOnLaunch));
        o.Set(L"model", json::Value::MkStr(s.model));
        o.Set(L"launchModels", json::Value::MkStr(s.launchModels));
        o.Set(L"modelFamilies", json::Value::MkStr(s.modelFamilies));
        o.Set(L"includeCoAuthoredBy", json::Value::MkBool(s.includeCoAuthoredBy));
        o.Set(L"env", json::Value::MkStr(s.env));
        o.Set(L"claudeExePath", json::Value::MkStr(s.claudeExePath));
        o.Set(L"defaultAutorunnerMode", json::Value::MkStr(ToString(s.defaultAutorunnerMode)));
        o.Set(L"maxAutoSends", json::Value::MkNum(s.maxAutoSends));
        o.Set(L"stopOnError", json::Value::MkBool(s.stopOnError));
        o.Set(L"pauseOnHumanInput", json::Value::MkBool(s.pauseOnHumanInput));
        o.Set(L"preserveDraftOnSend", json::Value::MkBool(s.preserveDraftOnSend));
        o.Set(L"draftSwapUseCtrlS", json::Value::MkBool(s.draftSwapUseCtrlS));
        o.Set(L"verifySendBeforeSubmit", json::Value::MkBool(s.verifySendBeforeSubmit));
        o.Set(L"restoreDraftOnResume", json::Value::MkBool(s.restoreDraftOnResume));
        o.Set(L"carryDraftOnFork", json::Value::MkBool(s.carryDraftOnFork)); // PENDING_INPUT.md §11 — the fork carry
        o.Set(L"resumeApiErrorTurns", json::Value::MkBool(s.resumeApiErrorTurns)); // HOOKS.md "API-error turns" — the rewind before a resume
        o.Set(L"autoRestartOnConnectionLost", json::Value::MkBool(s.autoRestartOnConnectionLost)); // HOOKS.md "Connection lost mid-response — the automatic restart"
        o.Set(L"wakeAfterStoppedBackgroundWork", json::Value::MkBool(s.wakeAfterStoppedBackgroundWork)); // HOOKS.md "Background work a restart stopped — the wake"
        o.Set(L"confirmBeforeKill", json::Value::MkBool(s.confirmBeforeKill));
        o.Set(L"reapOrphanedSessions", json::Value::MkBool(s.reapOrphanedSessions));
        // AGENT_MANAGER.md "The low-RAM park": saved clamped, as every reader reads them (0 = off).
        o.Set(L"lowRamParkBelowMb", json::Value::MkNum(ClampLowRamParkBelowMb(s.lowRamParkBelowMb)));
        o.Set(L"lowRamParkIdleHours", json::Value::MkNum(ClampLowRamParkIdleHours(s.lowRamParkIdleHours)));
        o.Set(L"idleParkAlways", json::Value::MkBool(s.idleParkAlways)); // the park's "Always" mode (the owner's pick of 2026-12-21)
        o.Set(L"uiStallAutoRestart", json::Value::MkBool(s.uiStallAutoRestart));
        // PERSISTENCE.md §18: several windows at start (the cog's Behavior -> STARTUP; also written before the engine exists by
        // the startup question's "Remember my choice", ReopenWindowsPrompt.h) — the word, through the ONE shared spelling.
        o.Set(std::wstring{ kReopenWindowsAtStartKey }, json::Value::MkStr(std::wstring{ ReopenWindowsAtStartToken(s.reopenWindowsAtStart) }));
        o.Set(L"softwareRendering", json::Value::MkBool(s.softwareRendering)); // RENDERING.md — CPU (WARP) instead of the GPU
        // RENDERING.md §4c ("Hidden tabs"): off-screen terminals draw nothing, and give back their GPU
        // device after the delay.
        o.Set(L"pauseHiddenTerminals", json::Value::MkBool(s.pauseHiddenTerminals));
        o.Set(L"releaseHiddenTerminalDevices", json::Value::MkBool(s.releaseHiddenTerminalDevices));
        o.Set(L"releaseHiddenTerminalDevicesAfterSeconds", json::Value::MkNum(ClampHiddenTerminalReleaseSeconds(s.releaseHiddenTerminalDevicesAfterSeconds)));
        o.Set(L"tabRenameCommitMode", json::Value::MkStr(ToString(s.tabRenameCommitMode)));
        o.Set(L"defaultLaunchDir", json::Value::MkStr(s.defaultLaunchDir));
        o.Set(L"waitingForYouTimeoutMinutes", json::Value::MkNum(s.waitingForYouTimeoutMinutes));
        o.Set(L"serverCacheMinutes", json::Value::MkNum(s.serverCacheMinutes));
        o.Set(L"recentDirsLimit", json::Value::MkNum(s.recentDirsLimit));
        o.Set(L"maxTags", json::Value::MkNum(s.maxTags));
        o.Set(L"tooltipTagsOpacity", json::Value::MkNum(s.tooltipTagsOpacity));
        o.Set(L"showTabCloseButton", json::Value::MkBool(s.showTabCloseButton));
        o.Set(L"closeTabOnMiddleClick", json::Value::MkBool(s.closeTabOnMiddleClick));
        o.Set(L"alwaysShowHomeButton", json::Value::MkBool(s.alwaysShowHomeButton)); // RETIRED (nothing reads it — Home is the Agent Manager's only entry point, always shown); round-tripped so older settings stay byte-stable
        o.Set(L"showTabIcon", json::Value::MkBool(s.showTabIcon));
        o.Set(L"autoHideTabRow", json::Value::MkBool(s.autoHideTabRow)); // TAB_STRIP.md "Auto-hiding the tab row" — written by the ▾ menu item's / cog switch's own RMW
        // Tab sizing (the cog's Tabs & Overlay "TAB SIZE" section) — the width mode + px bounds, the title
        // font, and the tab's minimum height. Written already clamped (the cog Save + the load both clamp).
        o.Set(L"tabWidthMode", json::Value::MkStr(ToString(s.tabWidthMode)));
        o.Set(L"tabMinWidth", json::Value::MkNum(s.tabMinWidth));
        o.Set(L"tabMaxWidth", json::Value::MkNum(s.tabMaxWidth));
        o.Set(L"tabTitleFontSize", json::Value::MkNum(s.tabTitleFontSize));
        o.Set(L"tabTitleFontWeight", json::Value::MkStr(ToString(s.tabTitleFontWeight)));
        o.Set(L"tabMinHeight", json::Value::MkNum(s.tabMinHeight));
        o.Set(L"tabTitleNaming", json::Value::MkStr(ToString(s.tabTitleNaming)));
        o.Set(L"tabTitleCase", json::Value::MkStr(ToString(s.tabTitleCase)));
        o.Set(L"tabTitleSpacesToUnderscores", json::Value::MkBool(s.tabTitleSpacesToUnderscores));
        o.Set(L"favoriteIcon", json::Value::MkStr(ToString(s.favoriteIcon)));
        o.Set(L"tabColorMode", json::Value::MkStr(ToString(s.tabColorMode)));
        o.Set(L"inferGitRoot", json::Value::MkBool(s.inferGitRoot));
        o.Set(L"flashRingColor", json::Value::MkStr(s.flashRingColor));
        o.Set(L"pendingDotsLightColor", json::Value::MkStr(s.pendingDotsLightColor));
        o.Set(L"pendingDotsDarkColor", json::Value::MkStr(s.pendingDotsDarkColor));
        o.Set(L"showTabOverlay", json::Value::MkBool(s.showTabOverlay));
        o.Set(L"tabOverlayRestOpacity", json::Value::MkNum(s.tabOverlayRestOpacity));
        o.Set(L"tabOverlayHoverOpacity", json::Value::MkNum(s.tabOverlayHoverOpacity));
        o.Set(L"showSummaryPanel", json::Value::MkBool(s.showSummaryPanel));
        o.Set(L"summaryPanelWrapNewlines", json::Value::MkBool(s.summaryPanelWrapNewlines));
        o.Set(L"summaryPanelTruncate", json::Value::MkBool(s.summaryPanelTruncate));
        o.Set(L"summaryPanelShowHistory", json::Value::MkBool(s.summaryPanelShowHistory)); // replaces "summaryPanelShowPrevious" (no longer written)
        o.Set(L"tabColorPickerCustomOpen", json::Value::MkBool(s.tabColorPickerCustomOpen));
        o.Set(L"tabColorPickerAdvancedOpen", json::Value::MkBool(s.tabColorPickerAdvancedOpen));
        o.Set(L"transcriptOverlayLevel", json::Value::MkStr(s.transcriptOverlayLevel)); // the level the transcript overlay opens at (the overlay's own RMW)
        o.Set(L"transcriptOverlayWrapLines", json::Value::MkBool(s.transcriptOverlayWrapLines)); // the transcript overlay's ↵ line-wrap toggle (the overlay's own RMW)
        o.Set(L"transcriptOverlayShowChain", json::Value::MkBool(s.transcriptOverlayShowChain)); // the transcript overlay's chain toggle (the overlay's own RMW; TRANSCRIPT_OVERLAY.md §3p)
        o.Set(L"transcriptOverlayFullScreen", json::Value::MkBool(s.transcriptOverlayFullScreen)); // the transcript overlay's ⛶ full-screen toggle (the overlay's own RMW; TRANSCRIPT_OVERLAY.md §3n)
        o.Set(L"transcriptOverlayDiffShowTemp", json::Value::MkBool(s.transcriptOverlayDiffShowTemp)); // the Diff tab's temp button (the overlay's own RMW; TRANSCRIPT_OVERLAY.md §3l "Temp files")
        o.Set(L"transcriptOverlayDiffSyncOutline", json::Value::MkBool(s.transcriptOverlayDiffSyncOutline)); // the Diff tab's sync button (the overlay's own RMW; TRANSCRIPT_OVERLAY.md §3l "Scroll sync")
        o.Set(L"transcriptOverlayDiffOutlineWidth", json::Value::MkNum(s.transcriptOverlayDiffOutlineWidth)); // the Diff outline's dragged width, 0 = default (the overlay's own RMW)
        o.Set(L"transcriptOverlayCodeTheme", json::Value::MkStr(s.transcriptOverlayCodeTheme)); // the code highlighting theme's id (the overlay's own RMW; TRANSCRIPT_OVERLAY.md §3o)
        // The transcript overlay's box tabs (TRANSCRIPT_OVERLAY.md §3j): each tab's ticked box names, written verbatim (a name
        // this build does not know stays: a newer build's box keeps its tick). The overlay's own RMW, per click.
        const auto boxNames = [](const std::vector<std::wstring>& names) {
            auto list = json::Value::MkArr();
            for (const auto& name : names)
            {
                list.Push(json::Value::MkStr(name));
            }
            return list;
        };
        o.Set(L"transcriptOverlayCustomBoxes", boxNames(s.transcriptOverlayCustomBoxes));
        o.Set(L"transcriptOverlayUserOnlyBoxes", boxNames(s.transcriptOverlayUserOnlyBoxes));
        o.Set(L"transcriptOverlayAssistantOnlyBoxes", boxNames(s.transcriptOverlayAssistantOnlyBoxes));
        o.Set(L"launcherKind", json::Value::MkStr(s.launcherKind)); // the kind the launcher card opens on (the card's own RMW; TAB_STRIP.md "The + button: the launcher")
        o.Set(L"sessionsAiThinkingLevel", json::Value::MkStr(s.sessionsAiThinkingLevel)); // the Sessions AI search's thinking level (the page's own RMW)
        // The AI search's park delay (the cog's SESSIONS tab, "AI SEARCH"): written clamped, so the file never holds a value
        // the loader would read differently.
        o.Set(L"sessionsAiParkMinutes", json::Value::MkNum(ClampSessionsAiParkMinutes(s.sessionsAiParkMinutes)));
        // The session database (SESSIONS_DB.md): its mode, the refresh tick's period (D16), DuckDB's limits.
        o.Set(L"sessionDbMode", json::Value::MkStr(ToString(s.sessionDbMode)));
        o.Set(L"sessionDbRefreshSeconds", json::Value::MkNum(ClampSessionDbRefreshSeconds(s.sessionDbRefreshSeconds)));
        o.Set(L"sessionDbThreads", json::Value::MkNum(ClampSessionDbThreads(s.sessionDbThreads)));
        o.Set(L"sessionDbMemoryMb", json::Value::MkNum(ClampSessionDbMemoryMb(s.sessionDbMemoryMb)));
        o.Set(L"treeSort", json::Value::MkStr(ToString(s.treeSort)));
        o.Set(L"boardSort", json::Value::MkStr(ToString(s.boardSort)));
        o.Set(L"autoTestingShowsSummary", json::Value::MkBool(s.autoTestingShowsSummary));
        o.Set(L"archiveSplitFraction", json::Value::MkNum(s.archiveSplitFraction));
        o.Set(L"summaryPanelWidthFraction", json::Value::MkNum(s.summaryPanelWidthFraction));
        o.Set(L"summaryPanelHeightFraction", json::Value::MkNum(s.summaryPanelHeightFraction));
        // Side panel (window chrome): the GLOBAL new-window defaults — every splitter release /
        // collapse / dock flip RMWs these ("last one to adjust sets the default"); per-window live
        // values ride windows/<id>.json, never here.
        o.Set(L"sidePanelOnLeft", json::Value::MkBool(s.sidePanelOnLeft));
        o.Set(L"sidePanelWidthFraction", json::Value::MkNum(s.sidePanelWidthFraction));
        o.Set(L"sidePanelSplitFraction", json::Value::MkNum(s.sidePanelSplitFraction));
        o.Set(L"sidePanelCollapsed", json::Value::MkBool(s.sidePanelCollapsed));
        o.Set(L"sidePanelSummaryHidden", json::Value::MkBool(s.sidePanelSummaryHidden)); // the "Sum" toggle OFF (cards show the rich session tooltip) — a new-window default like the collapse
        o.Set(L"sidePanelAiMode", json::Value::MkBool(s.sidePanelAiMode)); // the filter box's "AI" toggle ON (the card area shows the AI search) — a new-window default like "Sum"
        // The header's "Sess" toggle and its hover panel's scopes (SIDE_PANEL.md §2r) — new-window defaults like "Sum". The scopes
        // are written as their TOKENS ("paths prompts"; "" = none), never the bit mask.
        o.Set(L"sidePanelHistory", json::Value::MkBool(s.sidePanelHistory));
        o.Set(L"sidePanelHistoryScopes", json::Value::MkStr(SidePanelHistoryScopeTokens(s.sidePanelHistoryScopes)));
        // The Closed button's third view and the Search button (SIDE_PANEL.md §2w) — new-window defaults like "Sum". The third
        // view is a key of its OWN beside sidePanelHistory, which stays a boolean every older build can read.
        o.Set(L"sidePanelHistoryOnly", json::Value::MkBool(s.sidePanelHistoryOnly));
        o.Set(L"sidePanelSearchHidden", json::Value::MkBool(s.sidePanelSearchHidden));
        // The header's hidden buttons (SIDE_PANEL.md §2w "The buttons you see") — GLOBAL, their words as they stand ("" = every
        // button shown), so a newer build's button survives a save here. And what a click on ‹ › does (TAB_TRAIL.md) — GLOBAL.
        o.Set(L"sidePanelHiddenButtons", json::Value::MkStr(s.sidePanelHiddenButtons));
        o.Set(L"tabArrowsNeighbor", json::Value::MkBool(s.tabArrowsNeighbor));
        // The ⋯ menu's ⌖ "Scroll to the selected tab" (SIDE_PANEL.md §2x) — a GLOBAL behavior preference (no per-window copy), not a
        // new-window default.
        o.Set(L"sidePanelTabCardInView", json::Value::MkBool(s.sidePanelTabCardInView));
        // The funnel panel's expanded sections (SIDE_PANEL.md §2l "The sections remember") — GLOBAL, written as the sections'
        // tokens ("state tag active"; "" = every section folded), never the mask's number.
        o.Set(L"sidePanelFilterSections", json::Value::MkStr(SidePanelFilterSectionTokens(s.sidePanelFilterSections)));
        // The collapsed card's leather (SIDE_PANEL.md §2q) — a cog FORM setting, GLOBAL; written as its word, never the integer.
        o.Set(std::wstring{ kSidePanelCardLeatherKey }, json::Value::MkStr(std::wstring{ SidePanelCardLeatherToken(s.sidePanelCardLeather) }));
        o.Set(L"allowUpdatePrerelease", json::Value::MkBool(s.allowUpdatePrerelease));
        o.Set(L"allowUpdateNightly", json::Value::MkBool(s.allowUpdateNightly)); // NIGHTLY opt-in (warning-gated; tag contains "nightly" — Updater.h)
        o.Set(L"debugMode", json::Value::MkBool(s.debugMode)); // About-tab "Enable Debug Mode" — the durable --debug twin (ProfileBootstrap.h IsDebugPackage)
        o.Set(L"updateSkippedVersion", json::Value::MkStr(s.updateSkippedVersion));
        o.Set(L"updatePostponedUntilUnixMs", json::Value::MkNum(static_cast<double>(s.updatePostponedUntilUnixMs)));
        // System notifications (the cog's "Notifications" tab): the Running -> X toast switches.
        o.Set(L"notificationsEnabled", json::Value::MkBool(s.notificationsEnabled));
        o.Set(L"notifyOnWaiting", json::Value::MkBool(s.notifyOnWaiting));
        o.Set(L"notifyOnNeedsApproval", json::Value::MkBool(s.notifyOnNeedsApproval));
        o.Set(L"notifyOnIdle", json::Value::MkBool(s.notifyOnIdle));
        o.Set(L"notifyOnDone", json::Value::MkBool(s.notifyOnDone));
        o.Set(L"notifyOnError", json::Value::MkBool(s.notifyOnError));
        o.Set(L"notifySuppressFocused", json::Value::MkBool(s.notifySuppressFocused));
        o.Set(L"notifySound", json::Value::MkBool(s.notifySound));
        o.Set(L"taskbarUnreadBadge", json::Value::MkBool(s.taskbarUnreadBadge)); // the taskbar-button unread count (NOTIFICATIONS.md section 8)
        o.Set(L"taskbarUnreadThumbnailFrame", json::Value::MkBool(s.taskbarUnreadThumbnailFrame)); // the per-window taskbar preview frame (NOTIFICATIONS.md section 9)
        o.Set(L"notificationStyle", json::Value::MkStr(s.notificationStyle)); // "card" / "windows" / "original" (NOTIFICATIONS.md section 11)
        o.Set(L"notifySummary", json::Value::MkBool(s.notifySummary)); // the AI summary on a notification (NOTIFICATIONS.md section 11.4)
        o.Set(L"notifySummaryModel", json::Value::MkStr(s.notifySummaryModel));
        auto hidden = json::Value::MkArr();
        for (const auto& id : s.hiddenSessionIds)
        {
            hidden.Push(json::Value::MkStr(id));
        }
        o.Set(L"hiddenSessionIds", std::move(hidden));
        // BUNDLED_MODS.md: the bundled mods turned off in the cog's Claude tab (names, as written: one this build does not
        // ship stays, so a newer build's mod turned off there stays off).
        auto modsOff = json::Value::MkArr();
        for (const auto& name : s.bundledModsOff)
        {
            modsOff.Push(json::Value::MkStr(name));
        }
        o.Set(L"bundledModsOff", std::move(modsOff));
        // HOOKS.md "Question tools": the cog's QUESTION TOOLS box, verbatim (blank lines and '#' notes included), so the
        // box reopens exactly as typed; LexQuestionToolsText decides what applies. Always written, an empty string too:
        // a present empty key is the user's "no tool beyond AskUserQuestion", which the load must not re-seed.
        o.Set(L"questionTools", json::Value::MkStr(s.questionTools));
        // Slash commands (COMMANDS.md §6a — the cog's "Commands" tab): the /handover family's
        // configured names + enables (cog-owned), plus the ENGINE-owned materialized-name markers
        // (which name's definition file the last engine init wrote; "" == none — disabled/failed).
        o.Set(L"commandHandoverName", json::Value::MkStr(s.commandHandoverName));
        o.Set(L"commandHandoverEnabled", json::Value::MkBool(s.commandHandoverEnabled));
        o.Set(L"commandHandoverHereName", json::Value::MkStr(s.commandHandoverHereName));
        o.Set(L"commandHandoverHereEnabled", json::Value::MkBool(s.commandHandoverHereEnabled));
        o.Set(L"commandHandoverStandbyName", json::Value::MkStr(s.commandHandoverStandbyName));
        o.Set(L"commandHandoverStandbyEnabled", json::Value::MkBool(s.commandHandoverStandbyEnabled));
        o.Set(L"commandHandoverMaterializedName", json::Value::MkStr(s.commandHandoverMaterializedName));
        o.Set(L"commandHandoverHereMaterializedName", json::Value::MkStr(s.commandHandoverHereMaterializedName));
        o.Set(L"commandHandoverStandbyMaterializedName", json::Value::MkStr(s.commandHandoverStandbyMaterializedName));
        // §6b successor shaping: per-command successor model ("" == Default), the family title
        // find/replace pair + file-match pattern (regexes stored VERBATIM — validated at use,
        // the cog warns live), and the delete-after-hand-off toggle.
        o.Set(L"commandHandoverSuccessorModel", json::Value::MkStr(s.commandHandoverSuccessorModel));
        o.Set(L"commandHandoverHereSuccessorModel", json::Value::MkStr(s.commandHandoverHereSuccessorModel));
        o.Set(L"commandHandoverStandbySuccessorModel", json::Value::MkStr(s.commandHandoverStandbySuccessorModel));
        o.Set(L"commandHandoverTitleFindRegex", json::Value::MkStr(s.commandHandoverTitleFindRegex));
        o.Set(L"commandHandoverTitleReplace", json::Value::MkStr(s.commandHandoverTitleReplace));
        o.Set(L"commandHandoverFileMatchRegex", json::Value::MkStr(s.commandHandoverFileMatchRegex));
        o.Set(L"commandHandoverDeleteFileAfterLaunch", json::Value::MkBool(s.commandHandoverDeleteFileAfterLaunch));
        o.Set(L"commandHandoverDeleteDeadlineMinutes", json::Value::MkNum(s.commandHandoverDeleteDeadlineMinutes));
        o.Set(L"commandHandoverWritePath", json::Value::MkStr(s.commandHandoverWritePath));
        o.Set(L"envDefaultsVersion", json::Value::MkNum(s.envDefaultsVersion));
        o.Set(L"claudeCleanupDaysSeeded", json::Value::MkBool(s.claudeCleanupDaysSeeded));
        // Agentmaster (MESSAGING.md — the cog's MESSAGING tab): the master switch, the paired Telegram user,
        // the idle grace (D25) and the Search agent's thinking level. The bot TOKEN is never written here
        // (Windows Credential Manager, MessagingService::StoreToken).
        o.Set(L"messagingEnabled", json::Value::MkBool(s.messagingEnabled));
        o.Set(L"messagingTelegramOwnerId", json::Value::MkStr(s.messagingTelegramOwnerId));
        o.Set(L"messagingIdleGraceMinutes", json::Value::MkNum(ClampMessagingIdleGraceMinutes(s.messagingIdleGraceMinutes)));
        o.Set(L"messagingSearchThinking", json::Value::MkStr(s.messagingSearchThinking));
        // §21.11: the topics' default mode (conversation only unless set) and the rich-message switch (on unless set).
        o.Set(L"messagingVerbose", json::Value::MkBool(s.messagingVerbose));
        o.Set(L"messagingRichMessages", json::Value::MkBool(s.messagingRichMessages));
        // §21.39: 📜 All Screen's default level word, written as stored (the service reads an unknown word as full).
        o.Set(L"messagingAllScreenLevel", json::Value::MkStr(s.messagingAllScreenLevel));
        // §21.42: whether the session cards carry the terminal's screen (on unless set).
        o.Set(L"messagingCardScreenshots", json::Value::MkBool(s.messagingCardScreenshots));
        // §21.32.4: the file links (their secret is in Credential Manager, never here).
        o.Set(L"messagingFileLinksMode", json::Value::MkStr(s.messagingFileLinksMode));
        o.Set(L"messagingFileLinkStation", json::Value::MkStr(s.messagingFileLinkStation));
        o.Set(L"messagingFileLinkPort", json::Value::MkNum(s.messagingFileLinkPort > 65535 ? 0 : s.messagingFileLinkPort));
        o.Set(L"messagingFileLinkLanBase", json::Value::MkStr(s.messagingFileLinkLanBase));
        o.Set(L"messagingFileLinkHostedBase", json::Value::MkStr(s.messagingFileLinkHostedBase));
        o.Set(L"messagingFileLinksExclude", json::Value::MkStr(s.messagingFileLinksExclude));
        // §21.43 (VOICE.md §6): the voice notes (the endpoint's API key is in Credential Manager, never here).
        o.Set(L"messagingVoiceEnabled", json::Value::MkBool(s.messagingVoiceEnabled));
        o.Set(L"voiceEngine", json::Value::MkStr(s.voiceEngine));
        o.Set(L"voiceWorkerCommand", json::Value::MkStr(s.voiceWorkerCommand));
        o.Set(L"voiceEndpoint", json::Value::MkStr(s.voiceEndpoint));
        o.Set(L"voiceModel", json::Value::MkStr(s.voiceModel));
        o.Set(L"voiceLanguage", json::Value::MkStr(s.voiceLanguage));
        o.Set(L"voiceUseSessionContext", json::Value::MkBool(s.voiceUseSessionContext));
        o.Set(L"voiceDictionary", json::Value::MkStr(s.voiceDictionary));
        o.Set(L"voiceWorkerIdleMinutes", json::Value::MkNum(ClampVoiceWorkerIdleMinutes(s.voiceWorkerIdleMinutes)));
        o.Set(L"voiceEchoTranscript", json::Value::MkBool(s.voiceEchoTranscript));
        o.Set(L"voiceCorrectionModel", json::Value::MkStr(s.voiceCorrectionModel));
        // AI_TITLES.md: the AI session titles' switches (Telegram on, every other launch off by default) and model.
        o.Set(L"aiTitleTelegramSessions", json::Value::MkBool(s.aiTitleTelegramSessions));
        o.Set(L"aiTitleOtherSessions", json::Value::MkBool(s.aiTitleOtherSessions));
        o.Set(L"aiTitleModel", json::Value::MkStr(s.aiTitleModel));
        // AI_TITLES.md §7a: the user's own instructions for the two naming calls, written as kept — "" (the built-in prompt) too,
        // so the file says plainly which call follows Agentmaster's wording. Multi-line text is one JSON string ("\n" escaped).
        o.Set(L"aiTitleInstructions", json::Value::MkStr(s.aiTitleInstructions));
        o.Set(L"aiRetitleInstructions", json::Value::MkStr(s.aiRetitleInstructions));
        return o;
    }

    AppSettings AppSettingsFromJson(const json::Value& v)
    {
        AppSettings s; // any missing field keeps the struct default (== prior hardcoded behavior)
        s.skipPermissions = v.BoolAt(L"skipPermissions", true);
        s.shimSkipPermissions = v.BoolAt(L"shimSkipPermissions", true); // absent => true: what the shim always did
        s.powerShell7Path = v.StrAt(L"powerShell7Path");
        s.powerShell7AskAtStart = v.BoolAt(L"powerShell7AskAtStart", true);
        // Absent => true: pre-trusting the workspace is what keeps an unattended tab off Claude's
        // startup trust modal, so an existing settings.json adopts it (there is nothing to preserve —
        // the dialog was never a feature anyone chose).
        s.trustWorkspaceOnLaunch = v.BoolAt(L"trustWorkspaceOnLaunch", true);
        s.model = v.StrAt(L"model");
        // Launch-model picker: gate the default on key PRESENCE, not emptiness — an ABSENT key
        // (a pre-picker settings.json) seeds the shipped kDefaultLaunchModels (the struct default),
        // while a PRESENT empty string is a deliberate "no models" (the user cleared the cog box;
        // every "Open New Session Here" submenu then offers just "Default") and must stay empty.
        if (v.Find(L"launchModels"))
        {
            s.launchModels = v.StrAt(L"launchModels");
            // ...but a PRESENT value that is still one of the lists we USED to ship as the default
            // (kSupersededLaunchModels — the pinned "Opus 4.8 | claude-opus-4-8" era) was never
            // edited by the user, so it upgrades to the current default. Presence-gating alone
            // would otherwise pin every existing install to the stale versioned ids forever.
            if (LaunchModelsAreSupersededDefault(s.launchModels))
            {
                s.launchModels = std::wstring{ kDefaultLaunchModels };
            }
        }
        // Current-model adornment: presence-gated like launchModels — an ABSENT key (an older
        // settings.json) seeds the shipped kDefaultModelFamilies (the struct default) so the cog
        // box shows the list ready to extend; a PRESENT value — even "" — is kept verbatim (the
        // display sites fall back to the built-ins on an empty parse, so nothing breaks).
        if (v.Find(L"modelFamilies"))
        {
            s.modelFamilies = v.StrAt(L"modelFamilies");
        }
        s.includeCoAuthoredBy = v.BoolAt(L"includeCoAuthoredBy", true);
        s.env = v.StrAt(L"env");
        s.claudeExePath = v.StrAt(L"claudeExePath");
        // Default Full (Agentmaster): a missing field => Full, matching the struct default so an
        // older / absent settings.json also opts every new session into Autorunner (a reopened
        // session keeps its own persisted mode).
        // MIGRATION: renamed from "defaultAutopilotMode" (Autopilot -> Tests Autorunner). Fall back
        // to the old key when the new one is absent so a pre-rename stored default survives.
        s.defaultAutorunnerMode = AutorunnerModeFromString(
            v.Find(L"defaultAutorunnerMode") ? v.StrAt(L"defaultAutorunnerMode", L"Full") :
                                               v.StrAt(L"defaultAutopilotMode", L"Full"));
        s.maxAutoSends = v.U32At(L"maxAutoSends", 100);
        s.stopOnError = v.BoolAt(L"stopOnError", true);
        s.pauseOnHumanInput = v.BoolAt(L"pauseOnHumanInput", true);
        s.preserveDraftOnSend = v.BoolAt(L"preserveDraftOnSend", true);
        s.draftSwapUseCtrlS = v.BoolAt(L"draftSwapUseCtrlS", true);
        s.verifySendBeforeSubmit = v.BoolAt(L"verifySendBeforeSubmit", true);
        s.restoreDraftOnResume = v.BoolAt(L"restoreDraftOnResume", true);
        s.carryDraftOnFork = v.BoolAt(L"carryDraftOnFork", true); // absent (a pre-§11 settings.json) => ON, the default
        s.resumeApiErrorTurns = v.BoolAt(L"resumeApiErrorTurns", true); // absent (every settings.json before the rewind existed) => ON, the default
        s.autoRestartOnConnectionLost = v.BoolAt(L"autoRestartOnConnectionLost", true); // absent (every settings.json before the automatic restart existed) => ON, the default
        s.wakeAfterStoppedBackgroundWork = v.BoolAt(L"wakeAfterStoppedBackgroundWork", true); // absent (every settings.json before the wake existed) => ON, the default
        s.confirmBeforeKill = v.BoolAt(L"confirmBeforeKill", true);
        s.reapOrphanedSessions = v.BoolAt(L"reapOrphanedSessions", true);
        // AGENT_MANAGER.md "The low-RAM park": absent (every settings.json before the feature) => off and 24 hours.
        s.lowRamParkBelowMb = ClampLowRamParkBelowMb(v.U32At(L"lowRamParkBelowMb", 0));
        s.lowRamParkIdleHours = ClampLowRamParkIdleHours(v.U32At(L"lowRamParkIdleHours", 24));
        s.idleParkAlways = v.BoolAt(L"idleParkAlways", false); // absent (every settings.json before 2026-12-21) => the RAM line alone, as before
        s.uiStallAutoRestart = v.BoolAt(L"uiStallAutoRestart", true);
        // PERSISTENCE.md §18: absent (every settings.json before the setting) or an unknown word => Ask, the question as before.
        s.reopenWindowsAtStart = ReopenWindowsAtStartFromToken(v.StrAt(kReopenWindowsAtStartKey));
        // Absent (every settings.json before this setting existed) => the GPU, the historical renderer.
        s.softwareRendering = v.BoolAt(L"softwareRendering", false);
        // RENDERING.md §4c: absent (every settings.json before these settings existed) => ON, ON, 60 s —
        // the new defaults, so an existing install gets the savings without visiting the cog. A stored 0
        // is meaningful (release at once), so U32At's absent-only fallback is the right accessor.
        s.pauseHiddenTerminals = v.BoolAt(L"pauseHiddenTerminals", true);
        s.releaseHiddenTerminalDevices = v.BoolAt(L"releaseHiddenTerminalDevices", true);
        s.releaseHiddenTerminalDevicesAfterSeconds = ClampHiddenTerminalReleaseSeconds(v.U32At(L"releaseHiddenTerminalDevicesAfterSeconds", 60));
        s.tabRenameCommitMode = TabRenameCommitModeFromString(v.StrAt(L"tabRenameCommitMode", L"shiftEnter"));
        s.defaultLaunchDir = v.StrAt(L"defaultLaunchDir");
        // A STORED 0 is meaningful (= never decay) — U32At only falls back when the key is absent.
        // RENAMED from "waitingDecayMinutes" on purpose (the Waiting-for-you behavior changed): the
        // legacy key is intentionally NOT read, so a pre-existing settings.json falls back to the new
        // 4320 (3d) default instead of carrying over a value tuned for the old 5-minute cache window.
        s.waitingForYouTimeoutMinutes = v.U32At(L"waitingForYouTimeoutMinutes", 4320);
        s.serverCacheMinutes = v.U32At(L"serverCacheMinutes", 5);
        s.recentDirsLimit = v.U32At(L"recentDirsLimit", 10);
        // Bookmark-tag global cap: absent => 20; clamped to the cog's 1..40 band (a hand-edited
        // 0/garbage self-heals to the default, an over-ceiling value to 40).
        s.maxTags = ClampMaxTags(v.U32At(L"maxTags", 20));
        // Tooltip tag-chip opacity: absent => 0.9 (90% solid); clamped to the cog slider's 0.1..1.0 band.
        s.tooltipTagsOpacity = ClampTooltipTagsOpacity(v.NumAt(L"tooltipTagsOpacity", 0.9));
        s.showTabCloseButton = v.BoolAt(L"showTabCloseButton", true); // absent => ON (theme-driven, the prior behavior)
        s.closeTabOnMiddleClick = v.BoolAt(L"closeTabOnMiddleClick", true); // absent => ON (close on middle click, the prior behavior)
        s.alwaysShowHomeButton = v.BoolAt(L"alwaysShowHomeButton", true); // RETIRED — read only to round-trip; the Home button is always shown now (absent => ON)
        s.showTabIcon = v.BoolAt(L"showTabIcon", false); // absent => OFF (tab icons HIDDEN by default — an Agentmaster override of stock WT, which shows them)
        s.autoHideTabRow = v.BoolAt(L"autoHideTabRow", false); // TAB_STRIP.md "Auto-hiding the tab row": absent => OFF (the row always shown, the behavior without the setting)
        // Tab sizing: every absent key lands its default (== the strip before these settings existed:
        // follow Terminal's own width mode, 130..240 px, a 12 pt Normal title, 32 px tall). The numbers
        // are band-clamped (0/garbage -> the default) and the width pair normalized (max >= min), so a
        // hand-edited settings.json can never hand MUX a crossed clamp range or a 0 px tab.
        s.tabWidthMode = TabStripWidthModeFromString(v.StrAt(L"tabWidthMode", L"terminal"));
        s.tabMinWidth = v.U32At(L"tabMinWidth", kDefaultTabMinWidth);
        s.tabMaxWidth = v.U32At(L"tabMaxWidth", kDefaultTabMaxWidth);
        NormalizeTabWidthRange(s.tabMinWidth, s.tabMaxWidth);
        s.tabTitleFontSize = ClampTabTitleFontSize(v.U32At(L"tabTitleFontSize", kDefaultTabTitleFontSize));
        s.tabTitleFontWeight = TabTitleFontWeightFromString(v.StrAt(L"tabTitleFontWeight", L"normal"));
        s.tabMinHeight = ClampTabMinHeight(v.U32At(L"tabMinHeight", kDefaultTabMinHeight));
        s.tabTitleNaming = TabTitleNamingFromString(v.StrAt(L"tabTitleNaming", L"lastWord")); // tab title naming: absent/unknown => LastWord (the default technique)
        s.tabTitleCase = TabTitleCaseFromString(v.StrAt(L"tabTitleCase", L"default")); // absent/unknown => keep the derived casing
        s.tabTitleSpacesToUnderscores = v.BoolAt(L"tabTitleSpacesToUnderscores", false); // absent => OFF (titles keep their spaces)
        s.favoriteIcon = FavoriteIconFromString(v.StrAt(L"favoriteIcon", L"crown")); // FAVORITES.md §5a: absent/unknown => Crown (the prior behavior)
        s.tabColorMode = TabColorModeFromString(v.StrAt(L"tabColorMode", L"workingDirectory")); // tab color modes: absent/unknown => shared-per-working-dir (the prior behavior)
        s.inferGitRoot = v.BoolAt(L"inferGitRoot", true); // "Use .git folder to infer": absent => ON (the inferred dir snaps to the enclosing git root)
        // Status-dot flash-ring color (with opacity in the alpha byte). Absent => "#CCFF0000" (red at
        // 80% opacity). Stored verbatim; the UI-layer parser (ParseArgbHexColor) falls back to that
        // default on a malformed value, so a hand-edited garbage string self-heals on next save.
        s.flashRingColor = v.StrAt(L"flashRingColor", L"#CCFF0000");
        // Unsent-draft "3 dots" contrast pair (PENDING_INPUT.md). Absent => the historical gold on dark
        // (#FFE0A92B) + a deep amber on light (#FF5A3E00). Stored verbatim; the UI-layer parser
        // (ParseArgbHexColor) falls back to these defaults on a malformed value, so a hand-edit self-heals.
        s.pendingDotsLightColor = v.StrAt(L"pendingDotsLightColor", L"#FFE0A92B");
        s.pendingDotsDarkColor = v.StrAt(L"pendingDotsDarkColor", L"#FF5A3E00");
        s.showTabOverlay = v.BoolAt(L"showTabOverlay", true);
        {
            // The per-tab overlay REST/HOVER opacities (TAB_OVERLAY.md): clamp each to (0, 1] and enforce
            // the rest <= hover invariant (the dual-thumb slider can't cross them; a hand-edit that does is
            // corrected here — keep hover, clamp rest down to it). A degenerate/absent value falls back to
            // the default look (rest 0.50, hover 1.0).
            double rest = v.NumAt(L"tabOverlayRestOpacity", 0.50);
            double hover = v.NumAt(L"tabOverlayHoverOpacity", 1.0);
            if (!(rest > 0.0 && rest <= 1.0))
            {
                rest = 0.50;
            }
            if (!(hover > 0.0 && hover <= 1.0))
            {
                hover = 1.0;
            }
            if (rest > hover)
            {
                rest = hover; // crossed -> clamp rest down to hover (preserve the hover intent)
            }
            s.tabOverlayRestOpacity = rest;
            s.tabOverlayHoverOpacity = hover;
        }
        s.showSummaryPanel = v.BoolAt(L"showSummaryPanel", true); // TAB_OVERLAY.md summary panel toggle (absent => ON by default)
        s.summaryPanelWrapNewlines = v.BoolAt(L"summaryPanelWrapNewlines", false); // TAB_OVERLAY.md: preserve message newlines (absent => OFF, the literal-\n look)
        s.summaryPanelTruncate = v.BoolAt(L"summaryPanelTruncate", true); // TAB_OVERLAY.md: truncate long messages (absent => ON by default, cap each message)
        // The summary's conversation chain: list the WHOLE conversation (absent => ON). A NEW key on purpose —
        // the former "summaryPanelShowPrevious" is deliberately NOT read: every install stored its `false`
        // (a settings write serializes the whole struct), which would hide the new default view everywhere.
        s.summaryPanelShowHistory = v.BoolAt(L"summaryPanelShowHistory", true);
        s.tabColorPickerCustomOpen = v.BoolAt(L"tabColorPickerCustomOpen", true); // tab color picker: open with the "Custom" color-picker panel expanded (absent => ON)
        s.tabColorPickerAdvancedOpen = v.BoolAt(L"tabColorPickerAdvancedOpen", true); // tab color picker: open with the picker's More/Less "advanced" RGB/HSV/Hex inputs expanded (absent => ON)
        // The transcript overlay's remembered level, kept verbatim: the overlay maps the name and opens an
        // unknown one at Default, so a hand-edited value can never break an open (absent => "default").
        s.transcriptOverlayLevel = v.StrAt(L"transcriptOverlayLevel", L"default");
        // The transcript overlay's ↵ line-wrap toggle (absent => ON: long lines wrap, the view as it was
        // before the toggle existed).
        s.transcriptOverlayWrapLines = v.BoolAt(L"transcriptOverlayWrapLines", true);
        // The transcript overlay's chain toggle (TRANSCRIPT_OVERLAY.md §3p; absent => ON: every session of the chain shows, the
        // view as it was before the toggle existed - the user's "checked by default").
        s.transcriptOverlayShowChain = v.BoolAt(L"transcriptOverlayShowChain", true);
        // The transcript overlay's ⛶ full-screen toggle (TRANSCRIPT_OVERLAY.md §3n; absent => OFF: the 94% × 84% card, the
        // view as it was before the toggle existed).
        s.transcriptOverlayFullScreen = v.BoolAt(L"transcriptOverlayFullScreen", false);
        // The Diff tab's temp button (TRANSCRIPT_OVERLAY.md §3l "Temp files"; absent => ON: every file shows, the tab as it
        // was before the button existed).
        s.transcriptOverlayDiffShowTemp = v.BoolAt(L"transcriptOverlayDiffShowTemp", true);
        // The Diff tab's sync button (TRANSCRIPT_OVERLAY.md §3l "Scroll sync"; absent => ON, the user's "checked by default")
        // and its outline's dragged width (absent, negative or not a number => 0 = the default width; the overlay clamps
        // every value it uses, so a huge hand edit only makes the outline as wide as allowed).
        s.transcriptOverlayDiffSyncOutline = v.BoolAt(L"transcriptOverlayDiffSyncOutline", true);
        {
            const double width = v.NumAt(L"transcriptOverlayDiffOutlineWidth", 0.0);
            s.transcriptOverlayDiffOutlineWidth = width > 0.0 ? width : 0.0;
        }
        // The code highlighting theme (TRANSCRIPT_OVERLAY.md §3o; absent => "rider-dark", the user's default). Kept verbatim:
        // an id this build does not know draws in the default (FindCodeTheme) and stays on disk for the build that knows it.
        s.transcriptOverlayCodeTheme = v.StrAt(L"transcriptOverlayCodeTheme", L"rider-dark");
        // The transcript overlay's box tabs (TRANSCRIPT_OVERLAY.md §3j): each tab's ticked box names, kept verbatim - the
        // overlay maps the names it knows and ignores the rest, so a newer build's box (or a hand edit) never breaks an open.
        // Absent (every settings.json from before the tabs) => empty => every box clear, the tab's side of Minimal. An entry
        // that is not a non-empty string is skipped (it can name no box).
        const auto readBoxNames = [&v](const wchar_t* key, std::vector<std::wstring>& names) {
            if (const auto* list = v.Find(key); list && list->type == json::Value::Type::Arr)
            {
                for (const auto& e : list->arr)
                {
                    if (e.type == json::Value::Type::Str && !e.str.empty())
                    {
                        names.push_back(e.str);
                    }
                }
            }
        };
        readBoxNames(L"transcriptOverlayCustomBoxes", s.transcriptOverlayCustomBoxes);
        readBoxNames(L"transcriptOverlayUserOnlyBoxes", s.transcriptOverlayUserOnlyBoxes);
        readBoxNames(L"transcriptOverlayAssistantOnlyBoxes", s.transcriptOverlayAssistantOnlyBoxes);
        // The launcher card's remembered kind, kept verbatim: the card parses the word (ParseLaunchKindToken) and opens an
        // unknown one, or a profile that is gone, on Claude — so a hand-edited value can never break an open (absent =>
        // "claude", what every launcher opened on before the kind chip).
        s.launcherKind = v.StrAt(L"launcherKind", L"claude");
        // The Sessions AI search's thinking level, kept verbatim: the agent parses the word and reads
        // an unknown one as "low", so a hand-edited value can never break a request (absent => "low",
        // the fastest level that works). A stored "off" — the default until 2026-11-01 — is kept as
        // it is too: the agent runs it as low (every request at off fails on Claude Code 2.1.310),
        // and the toggle's next click writes a real level.
        s.sessionsAiThinkingLevel = v.StrAt(L"sessionsAiThinkingLevel", L"low");
        // The AI search's park delay: absent => the 120-minute default; 0 or a value past a day is clamped by the one rule
        // every reader shares, so a hand-edited 0 can never end the process after every answer.
        s.sessionsAiParkMinutes = ClampSessionsAiParkMinutes(v.U32At(L"sessionsAiParkMinutes", 120));
        s.sessionDbMode = SessionDbModeFromString(v.StrAt(L"sessionDbMode", L"off")); // absent/unknown => Off (no service)
        s.sessionDbRefreshSeconds = ClampSessionDbRefreshSeconds(v.U32At(L"sessionDbRefreshSeconds", 5));
        s.sessionDbThreads = ClampSessionDbThreads(v.U32At(L"sessionDbThreads", 4));
        s.sessionDbMemoryMb = ClampSessionDbMemoryMb(v.U32At(L"sessionDbMemoryMb", 1024));
        // Explorer Tree sort. Absent => the tree's MostRecent default (AppSettings::treeSort), the token a fresh
        // AppSettings would write. A stored token always wins, "newest" (the earlier default) included.
        s.treeSort = ExplorerSortFromString(v.StrAt(L"treeSort", L"recent"));
        // Triage Board sort (a separate global from treeSort; the side panel's card order too). Absent => the
        // board's MostRecent default (AppSettings::boardSort); a stored token wins, "active" (the earlier default)
        // included. A stored "pid" would deserialize fine but the board never produces it (its cycle skips ByPid),
        // so it can only arrive via a hand-edit.
        s.boardSort = ExplorerSortFromString(v.StrAt(L"boardSort", L"recent"));
        // Manager Auto-Testing pane tab (Agentmaster): absent => Summary (true), the default tab.
        // MIGRATION: renamed from "flightPlanShowsSummary" (Flight Plan -> Auto Testing). Fall back
        // to the old key when the new one is absent so a pre-rename choice survives.
        s.autoTestingShowsSummary = v.Find(L"autoTestingShowsSummary") ?
                                        v.BoolAt(L"autoTestingShowsSummary", true) :
                                        v.BoolAt(L"flightPlanShowsSummary", true);
        {
            // Same sane-band clamp as the Manager layout fractions — a corrupt/extreme value
            // must not collapse a pane (fall back to the 50/50 default instead).
            const double f = v.NumAt(L"archiveSplitFraction", 0.5);
            s.archiveSplitFraction = (f > 0.05 && f < 0.95) ? f : 0.5;
        }
        {
            // Summary panel size fractions (TAB_OVERLAY.md): 0 == "auto" (the original look). A stored
            // explicit fraction must be within the same band the resize grips clamp to — width
            // (0.08, 0.5], height (0.06, 0.75] — else fall back to 0 (auto), so a corrupt value can't
            // wedge the panel at a degenerate size.
            const double wf = v.NumAt(L"summaryPanelWidthFraction", 0.0);
            s.summaryPanelWidthFraction = (wf >= 0.08 && wf <= 0.5) ? wf : 0.0;
            const double hf = v.NumAt(L"summaryPanelHeightFraction", 0.0);
            s.summaryPanelHeightFraction = (hf >= 0.06 && hf <= 0.75) ? hf : 0.0;
        }
        {
            // Side panel (window chrome) GLOBAL new-window defaults. Unlike the summary-panel fractions
            // there is NO "auto" sentinel here — these ARE the fallback a fresh window uses — so an
            // absent/corrupt value lands on the shipped defaults (0.22 width / 0.5 split) instead of 0.
            // The bands mirror the drag clamps (width (0.10, 0.50] — never more than half the window;
            // split (0.15, 0.85) — both panel areas stay usable), so a hand-edited extreme can't
            // collapse the terminal or wedge a panel area to nothing.
            // The dock side's absent-key fallback MUST equal the struct default (LEFT): a settings.json
            // that merely predates the key would otherwise dock one way while a missing file docks the
            // other. A PRESENT value always wins, false included — a stored false is honored as RIGHT
            // even though a whole-struct save may have serialized it from the original RIGHT default;
            // it is deliberately not migrated (AppSettings::sidePanelOnLeft in SessionModels.h has why).
            s.sidePanelOnLeft = v.BoolAt(L"sidePanelOnLeft", true); // absent => dock LEFT (the default)
            const double pw = v.NumAt(L"sidePanelWidthFraction", 0.22);
            s.sidePanelWidthFraction = (pw >= 0.10 && pw <= 0.50) ? pw : 0.22;
            const double ps = v.NumAt(L"sidePanelSplitFraction", 0.5);
            s.sidePanelSplitFraction = (ps >= 0.15 && ps <= 0.85) ? ps : 0.5;
            s.sidePanelCollapsed = v.BoolAt(L"sidePanelCollapsed", false); // absent => expanded
            s.sidePanelSummaryHidden = v.BoolAt(L"sidePanelSummaryHidden", false); // absent => the summary area shown (the pre-toggle layout)
            s.sidePanelAiMode = v.BoolAt(L"sidePanelAiMode", false); // absent => the session cards (the pre-toggle layout); a new window opens in AI mode only after someone left one there last
            // The "Sess" toggle (SIDE_PANEL.md §2r): absent => off (the open cards alone, the list before the toggle). Its scopes:
            // the stored tokens, read leniently (an unknown token is skipped, a non-string reads as none), so a damaged value can
            // only search less widely.
            s.sidePanelHistory = v.BoolAt(L"sidePanelHistory", false);
            s.sidePanelHistoryScopes = ParseSidePanelHistoryScopeTokens(v.StrAt(L"sidePanelHistoryScopes"));
            // The third view and the Search button (SIDE_PANEL.md §2w): absent (a file from before them) or not a boolean => off,
            // the struct defaults: open and closed sessions while sidePanelHistory is on, and the filter box shown.
            s.sidePanelHistoryOnly = v.BoolAt(L"sidePanelHistoryOnly", false);
            s.sidePanelSearchHidden = v.BoolAt(L"sidePanelSearchHidden", false);
            // The hidden buttons' words, kept as they are (SidePanelHeader.h reads them; a word it does not know hides nothing);
            // absent or not a string => "", every button shown, so damage can never take the buttons away.
            s.sidePanelHiddenButtons = v.StrAt(L"sidePanelHiddenButtons");
            // A click on ‹ › (TAB_TRAIL.md "What a click on ‹ › does"): absent => along the trail, the behavior before the setting.
            s.tabArrowsNeighbor = v.BoolAt(L"tabArrowsNeighbor", false);
            // ⌖ "Scroll to the selected tab" (SIDE_PANEL.md §2x): absent => ON, the SAME value as the struct default, so a
            // settings.json from before the key existed behaves exactly like a missing file. A PRESENT
            // false is the user's explicit OFF and wins. ⚠ Its predecessor's key, sidePanelScrollToSelectedTab, is NOT read: an
            // OFF stored there was about a plain scroll to the nearest edge. Unread, it is kept in the file (PERSISTENCE.md §17).
            s.sidePanelTabCardInView = v.BoolAt(L"sidePanelTabCardInView", true);
            // The funnel panel's expanded sections (SIDE_PANEL.md §2l "The sections remember"): ABSENT (a file from before the
            // setting) => the default, Active within open — the SAME value as the struct default, so a pre-setting file and a
            // missing file behave alike; PRESENT => its tokens, read leniently (an unknown token is skipped), and a present ""
            // is the user's "every section folded", which wins. A non-string value reads as absent (a hand edit's damage
            // falls back to the default rather than folding everything).
            if (const auto* sections = v.Find(L"sidePanelFilterSections"); sections && sections->type == json::Value::Type::Str)
            {
                s.sidePanelFilterSections = ParseSidePanelFilterSectionTokens(sections->str);
            }
            else
            {
                s.sidePanelFilterSections = kDefaultSidePanelFilterSections;
            }
            // The collapsed card's leather (SIDE_PANEL.md §2q): a word; absent, empty or unknown (a hand edit, a newer
            // build's leather) => Cognac, the struct default, so a file from before the setting draws the default card.
            s.sidePanelCardLeather = SidePanelCardLeatherFromToken(v.StrAt(kSidePanelCardLeatherKey));
        }
        // Updater (Updater.h): the prerelease + nightly opt-ins + the skip/postpone state (the latter
        // two are written OUTSIDE the cog form by the updater's JSON RMW; the cog's Save preserves them).
        s.allowUpdatePrerelease = v.BoolAt(L"allowUpdatePrerelease", false);
        s.allowUpdateNightly = v.BoolAt(L"allowUpdateNightly", false); // NIGHTLY opt-in — default OFF: nightlies are always skipped unless explicitly accepted
        // Agentmaster (debug escape hatch; ProfileBootstrap.h): the About-tab "Enable Debug Mode" toggle —
        // the durable twin of --debug. Applied at startup via Profiles::ApplyPersistedDebugMode; default OFF.
        s.debugMode = v.BoolAt(L"debugMode", false);
        s.updateSkippedVersion = v.StrAt(L"updateSkippedVersion");
        s.updatePostponedUntilUnixMs = v.I64At(L"updatePostponedUntilUnixMs", 0);
        // System notifications (the cog's "Notifications" tab). Every switch defaults ON so a
        // pre-feature settings.json gets the default rule: a toast on Running -> anything else.
        s.notificationsEnabled = v.BoolAt(L"notificationsEnabled", true);
        s.notifyOnWaiting = v.BoolAt(L"notifyOnWaiting", true);
        s.notifyOnNeedsApproval = v.BoolAt(L"notifyOnNeedsApproval", true);
        s.notifyOnIdle = v.BoolAt(L"notifyOnIdle", true);
        s.notifyOnDone = v.BoolAt(L"notifyOnDone", true);
        s.notifyOnError = v.BoolAt(L"notifyOnError", true);
        s.notifySuppressFocused = v.BoolAt(L"notifySuppressFocused", true);
        s.notifySound = v.BoolAt(L"notifySound", true);
        // The taskbar-button unread count (NOTIFICATIONS.md section 8): absent in every pre-feature settings.json, so
        // missing => ON — the feature appears for existing installs too, with the cog switch to turn it off.
        s.taskbarUnreadBadge = v.BoolAt(L"taskbarUnreadBadge", true);
        // The per-window taskbar preview frame (NOTIFICATIONS.md section 9): absent in every older settings.json, so
        // missing => ON, the badge's rule — existing installs get the frame, with the cog switch to turn it off.
        s.taskbarUnreadThumbnailFrame = v.BoolAt(L"taskbarUnreadThumbnailFrame", true);
        // NOTIFICATIONS.md section 11 (2026-11-27): the notification's style and its AI summary. Absent in every older
        // settings.json: missing => the user's picks of that day — Agentmaster's own card, a summary written by Haiku 5.5.
        // The style word is kept as stored (ParseNotificationStyle reads anything but "windows" or "original" as the card, so a
        // garbled or newer word can never switch the style); an empty model reads as the default through
        // NotifySummaryModelOrDefault.
        s.notificationStyle = v.StrAt(L"notificationStyle", L"card");
        s.notifySummary = v.BoolAt(L"notifySummary", true);
        s.notifySummaryModel = CurrentAssistantModel(v.StrAt(L"notifySummaryModel", L"claude-haiku-5-5"));
        if (const auto* h = v.Find(L"hiddenSessionIds"); h && h->type == json::Value::Type::Arr)
        {
            for (const auto& e : h->arr)
            {
                if (e.type == json::Value::Type::Str && !e.str.empty())
                {
                    s.hiddenSessionIds.push_back(e.str);
                }
            }
        }
        // BUNDLED_MODS.md: absent in every settings.json from before the feature, so missing => empty => every bundled mod
        // loads (the cog's Claude tab turns each one off). An entry that is not a non-empty string is skipped.
        if (const auto* off = v.Find(L"bundledModsOff"); off && off->type == json::Value::Type::Arr)
        {
            for (const auto& e : off->arr)
            {
                if (e.type == json::Value::Type::Str && !e.str.empty())
                {
                    s.bundledModsOff.push_back(e.str);
                }
            }
        }
        // HOOKS.md "Question tools": PRESENCE-GATED like launchModels. An ABSENT key (every settings.json from before the
        // feature) keeps the struct's shipped default (kDefaultQuestionTools: the ask-user-html-question mod's tool), so
        // the feature reaches existing installs; a PRESENT string is the user's, an empty one included ("no tool beyond
        // AskUserQuestion"). A present value of another type (a hand edit) is no list the user wrote: the default stays.
        if (const auto* questionTools = v.Find(L"questionTools"); questionTools && questionTools->type == json::Value::Type::Str)
        {
            s.questionTools = questionTools->str;
        }
        // Slash commands (COMMANDS.md §6a). The configured NAMES normalize + collision-heal on
        // load (ResolveCommandNameTriple — a hand-edited junk value self-heals like maxTags, and
        // no two names can end up equal); enables default ON; absent keys reproduce the shipped
        // /handover + /handover-here + /handover-standby exactly. The MATERIALIZED markers record
        // engine reality ("the name whose file the last init wrote"): ABSENT (a pre-feature
        // settings.json) => the DEFAULT name — those installs have the default-named files on
        // disk, so a later rename knows what to migrate (for standby, whose file may simply never
        // have existed, the migration's remove of a nonexistent file is a no-op) — while a PRESENT
        // empty string == nothing materialized (disabled). Markers are normalized but NOT
        // collision-healed (they are facts, not preferences); the normalize keeps a hand-edit
        // from smuggling path separators into the reconcile's "<name>.md" delete.
        s.commandHandoverName = v.StrAt(L"commandHandoverName", kDefaultHandoverCommandName);
        s.commandHandoverHereName = v.StrAt(L"commandHandoverHereName", kDefaultHandoverHereCommandName);
        s.commandHandoverStandbyName = v.StrAt(L"commandHandoverStandbyName", kDefaultHandoverStandbyCommandName);
        ResolveCommandNameTriple(s.commandHandoverName, s.commandHandoverHereName, s.commandHandoverStandbyName);
        s.commandHandoverEnabled = v.BoolAt(L"commandHandoverEnabled", true);
        s.commandHandoverHereEnabled = v.BoolAt(L"commandHandoverHereEnabled", true);
        s.commandHandoverStandbyEnabled = v.BoolAt(L"commandHandoverStandbyEnabled", true);
        s.commandHandoverMaterializedName = NormalizeCommandName(v.StrAt(L"commandHandoverMaterializedName", kDefaultHandoverCommandName));
        s.commandHandoverHereMaterializedName = NormalizeCommandName(v.StrAt(L"commandHandoverHereMaterializedName", kDefaultHandoverHereCommandName));
        s.commandHandoverStandbyMaterializedName = NormalizeCommandName(v.StrAt(L"commandHandoverStandbyMaterializedName", kDefaultHandoverStandbyCommandName));
        // §6b successor shaping. The model ids + regexes read back VERBATIM (a regex is freeform
        // user input — RegexUtil guards every use, the cog validates live; normalizing here would
        // corrupt patterns). Absent keys => the shipped behavior (Default model, default
        // "(handover)" naming, the "handover" leaf hint, no delete).
        s.commandHandoverSuccessorModel = v.StrAt(L"commandHandoverSuccessorModel");
        s.commandHandoverHereSuccessorModel = v.StrAt(L"commandHandoverHereSuccessorModel");
        s.commandHandoverStandbySuccessorModel = v.StrAt(L"commandHandoverStandbySuccessorModel");
        // The three REGEX settings are PRESENCE-GATED (the launchModels idiom): an ABSENT key —
        // a pre-§6b settings.json, or a fresh install — seeds the SHIPPED DEFAULT (the struct
        // default), so the cog shows the real rule ready to edit instead of an empty box hiding a
        // code fallback; a PRESENT value is kept VERBATIM, including a deliberate empty string
        // (the user cleared the box == "fall back to the built-in behavior", which the consumers
        // still honor). Never normalized — a regex is freeform, validated at USE.
        if (v.Find(L"commandHandoverTitleFindRegex"))
        {
            s.commandHandoverTitleFindRegex = v.StrAt(L"commandHandoverTitleFindRegex");
        }
        if (v.Find(L"commandHandoverTitleReplace"))
        {
            s.commandHandoverTitleReplace = v.StrAt(L"commandHandoverTitleReplace");
        }
        if (v.Find(L"commandHandoverFileMatchRegex"))
        {
            s.commandHandoverFileMatchRegex = v.StrAt(L"commandHandoverFileMatchRegex");
        }
        // §6c WRITE PATH: presence-gated like the regexes — an ABSENT key seeds the shipped default
        // (the scratchpad), a PRESENT value is honored including "" (== the scratchpad too, the
        // cleared box). Normalized on the way in, so a hand-edited settings.json can never smuggle a
        // newline/backtick into the rendered definition line.
        if (v.Find(L"commandHandoverWritePath"))
        {
            s.commandHandoverWritePath = NormalizeCommandWritePath(v.StrAt(L"commandHandoverWritePath"));
        }
        // Delete-after: an ABSENT key (a FRESH install, or one predating this key) takes the struct
        // default OFF — never delete a briefing unless the user asked for it. An install that
        // already stored `true` keeps it (a made choice is never revoked). Its companion deadline is
        // how long we WAIT for the successor to start before giving up and keeping the file
        // (default 1440 == 24 h; a lazily-started background tab may not come up for hours).
        // NB: both fallbacks are the literal struct defaults (see AppSettings) rather than an
        // `AppSettings{}` temporary — constructing a full temporary of this large struct mid-parse
        // (every field, including the other command regex/model strings) crashed on startup (STL
        // debug container-proxy fault destructing it inside this same function).
        s.commandHandoverDeleteFileAfterLaunch = v.BoolAt(L"commandHandoverDeleteFileAfterLaunch", false);
        s.commandHandoverDeleteDeadlineMinutes = ClampCommandHandoverDeleteDeadlineMinutes(v.U32At(L"commandHandoverDeleteDeadlineMinutes", 1440));
        // Shipped-default seeding markers (ENV_VARS.md §8). Absent => 0 / false, so a pre-feature
        // settings.json runs the one-time seed once (new installs + updaters alike get the defaults).
        s.envDefaultsVersion = v.U32At(L"envDefaultsVersion", 0);
        s.claudeCleanupDaysSeeded = v.BoolAt(L"claudeCleanupDaysSeeded", false);
        // Agentmaster (MESSAGING.md): absent => off, nobody paired, a 10-minute grace, high thinking.
        s.messagingEnabled = v.BoolAt(L"messagingEnabled", false);
        s.messagingTelegramOwnerId = v.StrAt(L"messagingTelegramOwnerId");
        s.messagingIdleGraceMinutes = ClampMessagingIdleGraceMinutes(v.U32At(L"messagingIdleGraceMinutes", 10));
        s.messagingSearchThinking = v.StrAt(L"messagingSearchThinking", L"high");
        s.messagingVerbose = v.BoolAt(L"messagingVerbose", false); // §21.11: absent => the conversation only
        s.messagingRichMessages = v.BoolAt(L"messagingRichMessages", true); // §21.11: absent => rich messages
        s.messagingAllScreenLevel = v.StrAt(L"messagingAllScreenLevel", L"full"); // §21.39: absent => Full (the user's rule)
        s.messagingCardScreenshots = v.BoolAt(L"messagingCardScreenshots", true); // §21.42: absent => cards carry the screen (the user's request)
        // §21.32.4: absent => off, the install's default station and port, the first LAN address, https://example.com.
        s.messagingFileLinksMode = v.StrAt(L"messagingFileLinksMode", L"off");
        s.messagingFileLinkStation = v.StrAt(L"messagingFileLinkStation");
        {
            const uint32_t port = v.U32At(L"messagingFileLinkPort", 0);
            s.messagingFileLinkPort = port > 65535 ? 0 : port;
        }
        s.messagingFileLinkLanBase = v.StrAt(L"messagingFileLinkLanBase");
        s.messagingFileLinkHostedBase = v.StrAt(L"messagingFileLinkHostedBase");
        s.messagingFileLinksExclude = v.StrAt(L"messagingFileLinksExclude");
        // §21.43 (VOICE.md §6): absent => voice notes read, by a local worker, in English, with the session's context, echoed,
        // the worker ended after 10 idle minutes (each default reproduces a settings.json written before the feature).
        s.messagingVoiceEnabled = v.BoolAt(L"messagingVoiceEnabled", true);
        s.voiceEngine = v.StrAt(L"voiceEngine", L"worker");
        s.voiceWorkerCommand = v.StrAt(L"voiceWorkerCommand");
        s.voiceEndpoint = v.StrAt(L"voiceEndpoint");
        s.voiceModel = v.StrAt(L"voiceModel");
        s.voiceLanguage = v.StrAt(L"voiceLanguage", L"en");
        s.voiceUseSessionContext = v.BoolAt(L"voiceUseSessionContext", true);
        s.voiceDictionary = v.StrAt(L"voiceDictionary");
        s.voiceWorkerIdleMinutes = ClampVoiceWorkerIdleMinutes(v.U32At(L"voiceWorkerIdleMinutes", 10));
        s.voiceEchoTranscript = v.BoolAt(L"voiceEchoTranscript", true);
        // Absent => the assistants' model corrects each note; "off" is kept as written (the transcriber reads it as no correction).
        // Here and in the two other assistants' settings, the default an older build saved reads as today's.
        s.voiceCorrectionModel = CurrentAssistantModel(v.StrAt(L"voiceCorrectionModel", kAssistantModel));
        // AI_TITLES.md. Absent (a settings.json from before the feature) => the shipped defaults: a session the phone starts is
        // named by the model, every other launch keeps its folder name until the user turns the second switch on. The model is
        // kept as written ("" and "off" read as the default when a call is made: AiSessionTitle.h AiTitleModelOrDefault).
        s.aiTitleTelegramSessions = v.BoolAt(L"aiTitleTelegramSessions", true);
        s.aiTitleOtherSessions = v.BoolAt(L"aiTitleOtherSessions", false);
        s.aiTitleModel = CurrentAssistantModel(v.StrAt(L"aiTitleModel", kAssistantModel));
        // AI_TITLES.md §7a. Absent or "" => the built-in prompts. A hand-edited text is kept exactly as written here: the naming
        // call and the cog normalize it when they use it (AiTitleInstructionsOrDefault: LF line breaks, the length cap), so this
        // loader needs nothing of AiSessionTitle.h, and the other writers' read-modify-writes of settings.json carry the text as
        // it is; only the cog's Save writes it back normalized (AiTitleInstructionsToSave, from what its box shows).
        s.aiTitleInstructions = v.StrAt(L"aiTitleInstructions");
        s.aiRetitleInstructions = v.StrAt(L"aiRetitleInstructions");
        return s;
    }

    // ---- workspace persistence: the per-window record + its parts (M10) ----

    json::Value ToJson(const ManagerLayout& l)
    {
        auto o = json::Value::MkObj();
        o.Set(L"boardFraction", json::Value::MkNum(l.boardFraction));
        o.Set(L"treeFraction", json::Value::MkNum(l.treeFraction));
        return o;
    }

    ManagerLayout ManagerLayoutFromJson(const json::Value& v)
    {
        ManagerLayout l;
        // Same sane-band clamp as DeserializeLayout, so a corrupt fraction can't collapse a pane.
        auto sane = [](double x, double fb) { return (x > 0.05 && x < 0.95) ? x : fb; };
        l.boardFraction = sane(v.NumAt(L"boardFraction", l.boardFraction), l.boardFraction);
        l.treeFraction = sane(v.NumAt(L"treeFraction", l.treeFraction), l.treeFraction);
        return l;
    }

    json::Value ToJson(const WindowGeometry& g)
    {
        auto o = json::Value::MkObj();
        o.Set(L"hasPosition", json::Value::MkBool(g.hasPosition));
        o.Set(L"x", json::Value::MkNum(g.x));
        o.Set(L"y", json::Value::MkNum(g.y));
        o.Set(L"hasSize", json::Value::MkBool(g.hasSize));
        o.Set(L"width", json::Value::MkNum(g.width));
        o.Set(L"height", json::Value::MkNum(g.height));
        o.Set(L"launchMode", json::Value::MkStr(g.launchMode));
        // Agentmaster (PERSISTENCE.md §21): the window's normal rectangle — written only when captured, so a record without one
        // reads exactly as an older build wrote it; an older build keeps these members as its residue (PERSISTENCE.md §17).
        if (g.hasNormalRect)
        {
            o.Set(L"hasNormalRect", json::Value::MkBool(true));
            o.Set(L"normalLeft", json::Value::MkNum(g.normalLeft));
            o.Set(L"normalTop", json::Value::MkNum(g.normalTop));
            o.Set(L"normalWidth", json::Value::MkNum(g.normalWidth));
            o.Set(L"normalHeight", json::Value::MkNum(g.normalHeight));
            o.Set(L"normalDpi", json::Value::MkNum(g.normalDpi));
        }
        return o;
    }

    WindowGeometry GeometryFromJson(const json::Value& v)
    {
        WindowGeometry g;
        g.hasPosition = v.BoolAt(L"hasPosition", false);
        g.x = v.NumAt(L"x", 0);
        g.y = v.NumAt(L"y", 0);
        g.hasSize = v.BoolAt(L"hasSize", false);
        g.width = v.NumAt(L"width", 0);
        g.height = v.NumAt(L"height", 0);
        g.launchMode = v.StrAt(L"launchMode");
        // Agentmaster (PERSISTENCE.md §21): the normal rectangle, trusted only whole — a flag without a positive size, or a DPI
        // that is not a real one, reads as "none" (the restore then takes the older fields), never as a 0-px window.
        g.hasNormalRect = v.BoolAt(L"hasNormalRect", false);
        g.normalLeft = v.NumAt(L"normalLeft", 0);
        g.normalTop = v.NumAt(L"normalTop", 0);
        g.normalWidth = v.NumAt(L"normalWidth", 0);
        g.normalHeight = v.NumAt(L"normalHeight", 0);
        g.normalDpi = v.NumAt(L"normalDpi", 96);
        if (!(g.normalWidth > 0 && g.normalHeight > 0 && g.normalDpi >= 48 && g.normalDpi <= 1536))
        {
            g.hasNormalRect = false;
        }
        return g;
    }

    json::Value ToJson(const TabEntry& t)
    {
        auto o = json::Value::MkObj();
        o.Set(L"kind", json::Value::MkStr(t.kind == TabKind::Other ? L"Other" : (t.kind == TabKind::Codex ? L"Codex" : L"Claude")));
        if (t.kind == TabKind::Claude || t.kind == TabKind::Codex)
        {
            o.Set(L"sessionId", json::Value::MkStr(t.sessionId)); // a reference; the record (incl. the Codex resume uuid) lives in sessions.json
        }
        else
        {
            o.Set(L"actionsJson", json::Value::MkStr(t.actionsJson));
        }
        if (!t.tabColor.empty())
        {
            o.Set(L"tabColor", json::Value::MkStr(t.tabColor));
        }
        return o;
    }

    TabEntry TabEntryFromJson(const json::Value& v)
    {
        TabEntry t;
        const auto tk = v.StrAt(L"kind", L"Claude");
        t.kind = (tk == L"Other") ? TabKind::Other : (tk == L"Codex" ? TabKind::Codex : TabKind::Claude);
        if (t.kind == TabKind::Claude || t.kind == TabKind::Codex)
        {
            t.sessionId = v.StrAt(L"sessionId");
        }
        else
        {
            t.actionsJson = v.StrAt(L"actionsJson");
        }
        t.tabColor = v.StrAt(L"tabColor");
        return t;
    }

    json::Value ToJson(const ManagerState& m)
    {
        auto o = json::Value::MkObj();
        o.Set(L"selectedId", json::Value::MkStr(m.selectedId));
        o.Set(L"scopeDir", json::Value::MkStr(m.scopeDir));
        o.Set(L"selectedPromptId", json::Value::MkStr(m.selectedPromptId));
        auto cd = json::Value::MkArr();
        for (const auto& d : m.collapsedDirs)
        {
            cd.Push(json::Value::MkStr(d));
        }
        o.Set(L"collapsedDirs", std::move(cd));
        o.Set(L"layout", ToJson(m.layout));
        o.Set(L"treeScope", json::Value::MkNum(static_cast<double>(m.treeScope)));
        // Agentmaster (bookmark tags): the board's picked tag chips (OR filter), display-cased in
        // click order. Written unconditionally (like collapsedDirs) so the record shape is stable.
        auto bt = json::Value::MkArr();
        for (const auto& t : m.boardTagFilter)
        {
            bt.Push(json::Value::MkStr(t));
        }
        o.Set(L"boardTagFilter", std::move(bt));
        o.Set(L"boardShowUntagged", json::Value::MkBool(m.boardShowUntagged)); // the "Untagged" chip (default ON)
        return o;
    }

    ManagerState ManagerStateFromJson(const json::Value& v)
    {
        ManagerState m;
        m.selectedId = v.StrAt(L"selectedId");
        m.scopeDir = v.StrAt(L"scopeDir");
        m.selectedPromptId = v.StrAt(L"selectedPromptId");
        // The shared tree/board scope (0=LOCAL 1=GLOBAL 2=EXTERNAL); clamp an out-of-range value
        // (a hand-edited record) back to LOCAL rather than indexing a nonexistent mode.
        {
            const int scope = static_cast<int>(v.NumAt(L"treeScope", 0.0));
            m.treeScope = (scope >= 0 && scope <= 2) ? scope : 0;
        }
        if (const auto* cd = v.Find(L"collapsedDirs"); cd && cd->type == json::Value::Type::Arr)
        {
            for (const auto& dv : cd->arr)
            {
                if (dv.type == json::Value::Type::Str)
                {
                    m.collapsedDirs.push_back(dv.AsStr());
                }
            }
        }
        // Agentmaster (bookmark tags): the board's "Untagged" chip. Absent (a pre-feature record) =>
        // TRUE — the untagged cards show, which is what every board did before the chip existed.
        m.boardShowUntagged = v.BoolAt(L"boardShowUntagged", true);
        // Agentmaster (bookmark tags): the board's tag filter. Absent (a pre-feature record) => no
        // filter, i.e. the prior behavior of showing every card.
        if (const auto* bt = v.Find(L"boardTagFilter"); bt && bt->type == json::Value::Type::Arr)
        {
            for (const auto& tv : bt->arr)
            {
                if (tv.type == json::Value::Type::Str && !tv.AsStr().empty())
                {
                    m.boardTagFilter.push_back(tv.AsStr());
                }
            }
        }
        if (const auto* l = v.Find(L"layout"); l && l->type == json::Value::Type::Obj)
        {
            m.layout = ManagerLayoutFromJson(*l);
        }
        return m;
    }

    json::Value ToJson(const WindowRecord& w)
    {
        auto o = json::Value::MkObj();
        o.Set(L"windowId", json::Value::MkStr(w.windowId));
        o.Set(L"geometry", ToJson(w.geometry));
        auto tabs = json::Value::MkArr();
        for (const auto& t : w.tabs)
        {
            tabs.Push(ToJson(t));
        }
        o.Set(L"tabs", std::move(tabs));
        o.Set(L"selectedSessionId", json::Value::MkStr(w.selectedSessionId)); // stable id of the focused Claude tab
        o.Set(L"selectedTabIndex", json::Value::MkNum(static_cast<double>(w.selectedTabIndex))); // fallback for a shell tab
        // The window name (the caption while set; "" == unnamed). Written even when empty, unlike the side panel's
        // omitted sentinels below: a member every save writes is in the default document's template, which is what lets
        // the older-writer repair (PERSISTENCE.md §17) put a user's name back after a build that predates it saved the file.
        o.Set(L"name", json::Value::MkStr(w.name));
        o.Set(L"manager", ToJson(w.manager));
        o.Set(L"managerTabColor", json::Value::MkStr(w.managerTabColor)); // Agentmaster: RETIRED — the old Manager tab's per-window color ("#RRGGBB"; "" => none); round-tripped, never applied (the Manager is a page now)
        // Side panel (window chrome): this window's own layout. The UNSET sentinels are written only
        // conditionally — an unset field is OMITTED so the record keeps meaning "follow the global
        // default" instead of freezing a 0/-1 that a stricter future reader might misread.
        if (w.sidePanelWidthFraction > 0.0)
        {
            o.Set(L"sidePanelWidthFraction", json::Value::MkNum(w.sidePanelWidthFraction));
        }
        if (w.sidePanelSplitFraction > 0.0)
        {
            o.Set(L"sidePanelSplitFraction", json::Value::MkNum(w.sidePanelSplitFraction));
        }
        if (w.sidePanelCollapsed >= 0)
        {
            o.Set(L"sidePanelCollapsed", json::Value::MkBool(w.sidePanelCollapsed != 0));
        }
        if (w.sidePanelSummaryHidden >= 0)
        {
            o.Set(L"sidePanelSummaryHidden", json::Value::MkBool(w.sidePanelSummaryHidden != 0)); // the "Sum" toggle's per-window choice (absent == follow the global default)
        }
        if (w.sidePanelAiMode >= 0)
        {
            o.Set(L"sidePanelAiMode", json::Value::MkBool(w.sidePanelAiMode != 0)); // the filter box's "AI" toggle — per-window choice (absent == follow the global default)
        }
        // The "Sess" toggle and its scopes (SIDE_PANEL.md §2r): each written only once this window made its choice (the
        // tri-state's set values), so a window that never touched them keeps a record byte-identical to a pre-feature one and
        // keeps following the global defaults. The scopes as tokens: "" is a real choice (no scope), the absent key is "unset".
        if (w.sidePanelHistory >= 0)
        {
            o.Set(L"sidePanelHistory", json::Value::MkBool(w.sidePanelHistory != 0));
        }
        if (w.sidePanelHistoryScopes >= 0)
        {
            o.Set(L"sidePanelHistoryScopes", json::Value::MkStr(SidePanelHistoryScopeTokens(static_cast<uint32_t>(w.sidePanelHistoryScopes))));
        }
        // The Closed button's third view and the Search button (SIDE_PANEL.md §2w): each only once this window made its choice,
        // so a window from before them keeps its record byte-identical and keeps following the global defaults.
        if (w.sidePanelHistoryOnly >= 0)
        {
            o.Set(L"sidePanelHistoryOnly", json::Value::MkBool(w.sidePanelHistoryOnly != 0));
        }
        if (w.sidePanelSearchHidden >= 0)
        {
            o.Set(L"sidePanelSearchHidden", json::Value::MkBool(w.sidePanelSearchHidden != 0));
        }
        // The card-list SCOPE is a plain per-window bool with a FIXED default (LOCAL) and NO global
        // default to fall back to — so only a GLOBAL choice is worth a key: omitting `false` keeps a
        // never-flipped window's record byte-identical to a pre-feature one, and a reader can only
        // ever read an absent key as LOCAL (the safe direction — never another window's tabs).
        if (w.sidePanelGlobal)
        {
            o.Set(L"sidePanelGlobal", json::Value::MkBool(true));
        }
        // The card list's FILTERS (SIDE_PANEL.md §2l): per window only, like the scope. Written only while a filter is set —
        // an unfiltered window's record stays byte-identical to a pre-feature one — and normalized on the way out too, so a
        // record edited in memory past the rules (a relative folder, a duplicate tag) is never written as such.
        if (SidePanelFiltersActive(w.sidePanelFilters))
        {
            o.Set(L"sidePanelFilters", SidePanelFiltersToJson(NormalizeSidePanelFilters(w.sidePanelFilters)));
        }
        // The collapsed card's REACH (SIDE_PANEL.md §2t): this window's count of the distinct local days it was used with its
        // panel collapsed since the panel was last open, and the day the count last moved. Both keys together, and only once
        // the count has moved — a window whose card never counted a day keeps a record byte-identical to a pre-feature one,
        // and an absent pair reads as 0 days (the whole edge). The day as its "yyyy-mm-dd" text, so the file says which day
        // in words; the count clamped like the reader clamps it, so what is written always reads back the same.
        if (w.sidePanelCardLastDay > 0 || w.sidePanelCardDaysUnopened > 0)
        {
            o.Set(L"sidePanelCardLastDay", json::Value::MkStr(SidePanelCardDayText(w.sidePanelCardLastDay)));
            o.Set(L"sidePanelCardDaysUnopened", json::Value::MkNum(static_cast<double>(SidePanelCardDaysFromNumber(static_cast<double>(w.sidePanelCardDaysUnopened)))));
        }
        return o;
    }

    WindowRecord WindowRecordFromJson(const json::Value& v)
    {
        WindowRecord w;
        w.windowId = v.StrAt(L"windowId");
        if (const auto* g = v.Find(L"geometry"); g && g->type == json::Value::Type::Obj)
        {
            w.geometry = GeometryFromJson(*g);
        }
        if (const auto* tabs = v.Find(L"tabs"); tabs && tabs->type == json::Value::Type::Arr)
        {
            for (const auto& tv : tabs->arr)
            {
                w.tabs.push_back(TabEntryFromJson(tv));
            }
        }
        // Both unset (empty / -1) when absent — a record from before selected-tab persistence reopens
        // on the Agent Manager (the page now, the pinned tab then). selectedSessionId (stable Claude id) is
        // preferred on restore; selectedTabIndex is the shell-tab fallback.
        w.selectedSessionId = v.StrAt(L"selectedSessionId");
        w.selectedTabIndex = static_cast<int>(v.I64At(L"selectedTabIndex", -1));
        // The window name: absent (a record from before the feature) or not a string (hand-edited) reads unnamed, which
        // is exactly how every window behaved before — the caption follows the focused tab.
        w.name = v.StrAt(L"name");
        w.managerTabColor = v.StrAt(L"managerTabColor"); // RETIRED — read only to round-trip (empty when absent)
        // Side panel (window chrome): absent keys stay at the UNSET sentinels (0 fraction / -1
        // collapsed) so a pre-feature record follows the GLOBAL defaults at open. A stored fraction is
        // band-checked with the SAME bands as the AppSettings defaults (width (0.10, 0.50], split
        // (0.15, 0.85)); out-of-band reads as unset — corrupt per-window state degrades to the global
        // default rather than a degenerate layout.
        {
            const double pw = v.NumAt(L"sidePanelWidthFraction", 0.0);
            w.sidePanelWidthFraction = (pw >= 0.10 && pw <= 0.50) ? pw : 0.0;
            const double ps = v.NumAt(L"sidePanelSplitFraction", 0.0);
            w.sidePanelSplitFraction = (ps >= 0.15 && ps <= 0.85) ? ps : 0.0;
            // Tri-state: only a PRESENT bool commits the window to a choice; absent stays -1 (unset).
            if (const auto* c = v.Find(L"sidePanelCollapsed"); c && c->type == json::Value::Type::Bool)
            {
                w.sidePanelCollapsed = v.BoolAt(L"sidePanelCollapsed", false) ? 1 : 0;
            }
            // The "Sum" toggle: the same tri-state rule — only a PRESENT bool is a choice; absent (a record from
            // before the toggle, or a window that never touched it) stays -1 and follows the global default.
            if (const auto* h = v.Find(L"sidePanelSummaryHidden"); h && h->type == json::Value::Type::Bool)
            {
                w.sidePanelSummaryHidden = v.BoolAt(L"sidePanelSummaryHidden", false) ? 1 : 0;
            }
            // The "AI" toggle (SIDE_PANEL.md §2h): the same tri-state rule — only a PRESENT bool is this window's choice; an
            // absent key (a record from before the toggle) or a non-bool value stays -1 and follows the global default.
            if (const auto* a = v.Find(L"sidePanelAiMode"); a && a->type == json::Value::Type::Bool)
            {
                w.sidePanelAiMode = v.BoolAt(L"sidePanelAiMode", false) ? 1 : 0;
            }
            // The "Sess" toggle (SIDE_PANEL.md §2r): the same tri-state rule — only a PRESENT bool is this window's choice.
            if (const auto* h = v.Find(L"sidePanelHistory"); h && h->type == json::Value::Type::Bool)
            {
                w.sidePanelHistory = v.BoolAt(L"sidePanelHistory", false) ? 1 : 0;
            }
            // Its scopes: only a PRESENT string is this window's choice (an empty one = no scope); absent or another type stays
            // -1 and follows the global default. Unknown tokens are skipped (ParseSidePanelHistoryScopeTokens), never an error.
            if (const auto* sc = v.Find(L"sidePanelHistoryScopes"); sc && sc->type == json::Value::Type::Str)
            {
                w.sidePanelHistoryScopes = static_cast<int>(ParseSidePanelHistoryScopeTokens(sc->str));
            }
            // The third view and the Search button (SIDE_PANEL.md §2w): the same tri-state rule — only a PRESENT bool is this
            // window's choice; an absent key or another type stays -1 (SidePanelClosedViewSeed says what an absent "only" beside
            // a present sidePanelHistory means: open and closed, never the default's "only").
            if (const auto* only = v.Find(L"sidePanelHistoryOnly"); only && only->type == json::Value::Type::Bool)
            {
                w.sidePanelHistoryOnly = v.BoolAt(L"sidePanelHistoryOnly", false) ? 1 : 0;
            }
            if (const auto* hidden = v.Find(L"sidePanelSearchHidden"); hidden && hidden->type == json::Value::Type::Bool)
            {
                w.sidePanelSearchHidden = v.BoolAt(L"sidePanelSearchHidden", false) ? 1 : 0;
            }
            // Card-list scope: absent (a pre-feature record / a never-flipped window) or anything but a
            // true bool reads LOCAL — the fixed per-window default; there is no global setting for it
            // by design (SIDE_PANEL.md §4), so nothing else is consulted.
            w.sidePanelGlobal = v.BoolAt(L"sidePanelGlobal", false);
            // The card list's FILTERS (SIDE_PANEL.md §2l): absent (a pre-feature record, an unfiltered window) or not an
            // object reads as no filter; anything inside that is malformed reads as "not set" for that part alone
            // (SidePanelFiltersFromJson normalizes), so a corrupt value can only filter less, never hide cards for a reason
            // the chips row cannot show.
            if (const auto* f = v.Find(L"sidePanelFilters"))
            {
                w.sidePanelFilters = SidePanelFiltersFromJson(*f);
            }
            // The collapsed card's REACH (SIDE_PANEL.md §2t): absent (a pre-feature record, a window whose card never counted
            // a day) reads 0 / 0 — the whole edge. Read independently and forgivingly: a day that is not exactly
            // "yyyy-mm-dd" of a real date reads "no day" (the next day of use counts), a count that is not a number, negative
            // or fractional reads bounded (SidePanelCardDaysFromNumber), so a damaged record can only bring the whole edge
            // back sooner, never hide the card.
            w.sidePanelCardLastDay = SidePanelCardDayFromText(v.StrAt(L"sidePanelCardLastDay"));
            w.sidePanelCardDaysUnopened = SidePanelCardDaysFromNumber(v.NumAt(L"sidePanelCardDaysUnopened", 0.0));
        }
        if (const auto* m = v.Find(L"manager"); m && m->type == json::Value::Type::Obj)
        {
            w.manager = ManagerStateFromJson(*m);
        }
        return w;
    }

    // ---- whole document ----
    //
    // Agentmaster (PERSISTENCE.md §17): each document type is a pair — <Type>Document builds the document a saver writes,
    // <Type>FromDocument reads a parsed one — and Serialize / Deserialize are those two around Dump / Parse. The pair is
    // also the type's ROUND TRIP (StateRoundTrip: Document(FromDocument(disk))), which tells the save what a file holds
    // that this build would lose; keeping the saver, the loader and the round trip on the same two functions is what keeps
    // that judgment true when either side changes.

    namespace
    {
        // The sessions.json document: {"version":1,"sessions":[...]}.
        //   sessions - the fleet.
        //   returns  - the document.
        // Throws std::bad_alloc only.
        json::Value SessionsDocument(const std::vector<SessionInfo>& sessions)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& s : sessions)
            {
                arr.Push(ToJson(s));
            }
            root.Set(L"sessions", std::move(arr));
            return root;
        }

        // The fleet a parsed sessions.json holds (a document without a "sessions" array holds none).
        //   doc     - the parsed document.
        //   returns - the sessions, in file order.
        // Throws std::bad_alloc only.
        std::vector<SessionInfo> SessionsFromDocument(const json::Value& doc)
        {
            std::vector<SessionInfo> out;
            if (const auto* arr = doc.Find(L"sessions"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& sv : arr->arr)
                {
                    out.push_back(SessionFromJson(sv));
                }
            }
            return out;
        }

        // The templates.json document: {"version":1,"templates":[...]}.
        //   templates - the plan templates.
        //   returns   - the document.
        // Throws std::bad_alloc only.
        json::Value TemplatesDocument(const std::vector<PlanTemplate>& templates)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& t : templates)
            {
                arr.Push(ToJson(t));
            }
            root.Set(L"templates", std::move(arr));
            return root;
        }

        // The templates a parsed templates.json holds.
        //   doc     - the parsed document.
        //   returns - the templates, in file order.
        // Throws std::bad_alloc only.
        std::vector<PlanTemplate> TemplatesFromDocument(const json::Value& doc)
        {
            std::vector<PlanTemplate> out;
            if (const auto* arr = doc.Find(L"templates"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& tv : arr->arr)
                {
                    out.push_back(TemplateFromJson(tv));
                }
            }
            return out;
        }

        // The recent-dirs.json document: {"version":1,"dirs":[...]}.
        //   dirs    - the folders, most recent first.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value RecentDirsDocument(const std::vector<std::wstring>& dirs)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& d : dirs)
            {
                arr.Push(json::Value::MkStr(d));
            }
            root.Set(L"dirs", std::move(arr));
            return root;
        }

        // The folders a parsed recent-dirs.json holds (non-strings skipped).
        //   doc     - the parsed document.
        //   returns - the folders, in file order.
        // Throws std::bad_alloc only.
        std::vector<std::wstring> RecentDirsFromDocument(const json::Value& doc)
        {
            std::vector<std::wstring> out;
            if (const auto* arr = doc.Find(L"dirs"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& dv : arr->arr)
                {
                    if (dv.type == json::Value::Type::Str)
                    {
                        out.push_back(dv.AsStr());
                    }
                }
            }
            return out;
        }

        // The filter-folders.json document (SIDE_PANEL.md §2l "The By Folder submenu"): {"version":1,"folders":[...]}, By
        // Folder's pick history, most recent first — each entry the window record's own folder object
        // (SidePanelFolderHistoryToJson), so a picked folder has one shape in every file.
        //   history - the picks, as given.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value FilterFoldersDocument(const std::vector<SidePanelFolderFilter>& history)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            root.Set(L"folders", SidePanelFolderHistoryToJson(history));
            return root;
        }

        // The history a parsed filter-folders.json holds, normalized (SidePanelFolderHistoryFromJson: absolute folders, unique
        // by NormDirKey, at most kSidePanelFolderHistoryMax).
        //   doc     - the parsed document; anything but an object with a "folders" array reads as an empty history.
        //   returns - the history, most recent first.
        // Throws std::bad_alloc only.
        std::vector<SidePanelFolderFilter> FilterFoldersFromDocument(const json::Value& doc)
        {
            if (doc.type != json::Value::Type::Obj)
            {
                return {};
            }
            if (const auto* arr = doc.Find(L"folders"))
            {
                return SidePanelFolderHistoryFromJson(*arr); // a non-array reads as empty there
            }
            return {};
        }
    }

    std::wstring SerializeSessions(const std::vector<SessionInfo>& sessions)
    {
        return json::Dump(SessionsDocument(sessions));
    }

    std::vector<SessionInfo> DeserializeSessions(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return SessionsFromDocument(*parsed);
    }

    std::wstring SerializeTemplates(const std::vector<PlanTemplate>& templates)
    {
        return json::Dump(TemplatesDocument(templates));
    }

    std::vector<PlanTemplate> DeserializeTemplates(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return TemplatesFromDocument(*parsed);
    }

    std::wstring SerializeRecentDirs(const std::vector<std::wstring>& dirs)
    {
        return json::Dump(RecentDirsDocument(dirs));
    }

    std::vector<std::wstring> DeserializeRecentDirs(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return RecentDirsFromDocument(*parsed);
    }

    std::wstring SerializeFilterFolderHistory(const std::vector<SidePanelFolderFilter>& history)
    {
        return json::Dump(FilterFoldersDocument(history));
    }

    std::vector<SidePanelFolderFilter> DeserializeFilterFolderHistory(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {}; // no text (a missing file) or text that does not parse: no history
        }
        return FilterFoldersFromDocument(*parsed);
    }

    json::Value SessionsRoundTrip(const json::Value& disk)
    {
        return SessionsDocument(SessionsFromDocument(disk));
    }

    json::Value TemplatesRoundTrip(const json::Value& disk)
    {
        return TemplatesDocument(TemplatesFromDocument(disk));
    }

    json::Value RecentDirsRoundTrip(const json::Value& disk)
    {
        return RecentDirsDocument(RecentDirsFromDocument(disk));
    }

    json::Value FilterFoldersRoundTrip(const json::Value& disk)
    {
        return FilterFoldersDocument(FilterFoldersFromDocument(disk));
    }

    json::Value TabTrailRoundTrip(const json::Value& disk)
    {
        // No shell lookup: a document read from disk names every shell by its saved place (pending), which the writer keeps
        // as it is, so nothing here needs a live tab — and a round trip runs where no window exists (the start's repair).
        return TabTrailDocument(TabTrailFromDocument(disk), {});
    }

    namespace
    {
        // Trim a model id the way PushModelListEntry does (' ', '\t', '\r', '\n' at both ends), so
        // the "last" key always stores exactly the spelling the list's front entry got.
        //   id      - the raw id (typed, pasted, or read back from a hand-edited file).
        //   returns - the trimmed id; "" for an empty or blank one.
        // Throws std::bad_alloc only.
        std::wstring TrimModelId(std::wstring_view id)
        {
            const auto blank = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
            size_t b = 0, e = id.size();
            while (b < e && blank(id[b]))
            {
                ++b;
            }
            while (e > b && blank(id[e - 1]))
            {
                --e;
            }
            return std::wstring{ id.substr(b, e - b) };
        }

        // Where the model list lives: model-list.json in the ACTIVE profile (one per install).
        //   returns - the absolute path.
        // Throws std::bad_alloc only.
        std::wstring ModelListPath()
        {
            return AgentmasterStateDir() + L"\\model-list.json";
        }

        // The model-list.json document: {"version":1,"models":[...],"last":"..."} ("last" only when set).
        //   models        - the ids, in drop-down order.
        //   lastSpecified - the model the prompt opens with ("" = none committed yet).
        //   returns       - the document.
        // Throws std::bad_alloc only.
        json::Value ModelListDocument(const std::vector<std::wstring>& models, std::wstring_view lastSpecified)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& m : models)
            {
                arr.Push(json::Value::MkStr(m));
            }
            root.Set(L"models", std::move(arr));
            // Optional, so a profile that never committed a model keeps the exact pre-"last" document.
            if (!lastSpecified.empty())
            {
                root.Set(L"last", json::Value::MkStr(std::wstring{ lastSpecified }));
            }
            return root;
        }

        // The remembered model of a parsed model-list.json, trimmed ("" when missing, blank or not a string).
        //   doc     - the parsed document.
        //   returns - the id.
        // Throws std::bad_alloc only.
        std::wstring LastSpecifiedModelFromDocument(const json::Value& doc)
        {
            // StrAt yields "" for a missing or non-string key; the trim turns a blank one into "" too.
            return TrimModelId(doc.StrAt(L"last"));
        }

        // The ids of a parsed model-list.json (empty and non-string entries skipped).
        //   doc     - the parsed document.
        //   returns - the ids, in file order.
        // Throws std::bad_alloc only.
        std::vector<std::wstring> ModelListFromDocument(const json::Value& doc)
        {
            std::vector<std::wstring> out;
            if (const auto* arr = doc.Find(L"models"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& mv : arr->arr)
                {
                    if (mv.type == json::Value::Type::Str && !mv.AsStr().empty())
                    {
                        out.push_back(mv.AsStr());
                    }
                }
            }
            return out;
        }
    }

    std::wstring SerializeModelList(const std::vector<std::wstring>& models, std::wstring_view lastSpecified)
    {
        return json::Dump(ModelListDocument(models, lastSpecified));
    }

    std::wstring DeserializeLastSpecifiedModel(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return LastSpecifiedModelFromDocument(*parsed);
    }

    std::vector<std::wstring> DeserializeModelList(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return ModelListFromDocument(*parsed);
    }

    json::Value ModelListRoundTrip(const json::Value& disk)
    {
        return ModelListDocument(ModelListFromDocument(disk), LastSpecifiedModelFromDocument(disk));
    }

    std::vector<std::wstring> PushModelListEntry(std::vector<std::wstring> models, std::wstring_view id, size_t cap)
    {
        // Trim (a pasted id often carries surrounding whitespace).
        size_t b = 0, e = id.size();
        while (b < e && (id[b] == L' ' || id[b] == L'\t' || id[b] == L'\r' || id[b] == L'\n'))
        {
            ++b;
        }
        while (e > b && (id[e - 1] == L' ' || id[e - 1] == L'\t' || id[e - 1] == L'\r' || id[e - 1] == L'\n'))
        {
            --e;
        }
        const std::wstring trimmed{ id.substr(b, e - b) };
        if (trimmed.empty())
        {
            return models; // "" is "Default" — never an MRU entry
        }
        const auto fold = [](std::wstring_view s) {
            std::wstring f;
            f.reserve(s.size());
            for (wchar_t c : s)
            {
                f.push_back(static_cast<wchar_t>(std::towlower(c)));
            }
            return f;
        };
        const std::wstring key = fold(trimmed);
        // Drop any prior spelling of the same id, then re-insert at the front with the NEW spelling.
        models.erase(std::remove_if(models.begin(), models.end(), [&](const std::wstring& m) { return fold(m) == key; }), models.end());
        models.insert(models.begin(), trimmed);
        if (cap > 0 && models.size() > cap)
        {
            models.resize(cap);
        }
        return models;
    }

    namespace
    {
        // The open-windows.json document: {"version":1,"open":[...]}.
        //   windowIds - the windows open at exit.
        //   returns   - the document.
        // Throws std::bad_alloc only.
        json::Value OpenWindowsDocument(const std::vector<std::wstring>& windowIds)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& id : windowIds)
            {
                arr.Push(json::Value::MkStr(id));
            }
            root.Set(L"open", std::move(arr));
            return root;
        }

        // The window ids of a parsed open-windows.json (non-strings skipped).
        //   doc     - the parsed document.
        //   returns - the ids, in file order.
        // Throws std::bad_alloc only.
        std::vector<std::wstring> OpenWindowsFromDocument(const json::Value& doc)
        {
            std::vector<std::wstring> out;
            if (const auto* arr = doc.Find(L"open"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& dv : arr->arr)
                {
                    if (dv.type == json::Value::Type::Str)
                    {
                        out.push_back(dv.AsStr());
                    }
                }
            }
            return out;
        }

        // The layout.json document: {"version":1,"boardFraction":…,"treeFraction":…}.
        //   layout  - the Manager page's split fractions.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value LayoutDocument(const ManagerLayout& layout)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            root.Set(L"boardFraction", json::Value::MkNum(layout.boardFraction));
            root.Set(L"treeFraction", json::Value::MkNum(layout.treeFraction));
            return root;
        }

        // The layout a parsed layout.json holds, each fraction band-checked (out of band = the default).
        //   doc     - the parsed document.
        //   returns - the layout.
        // Never throws in practice (no allocation).
        ManagerLayout LayoutFromDocument(const json::Value& doc)
        {
            ManagerLayout layout; // defaults stand in for a missing/corrupt field
            // Keep each fraction inside a sane band so a hand-edited/corrupt file can never
            // collapse a pane to nothing. The out-of-band test also rejects NaN.
            auto sane = [](double v, double fallback) {
                return (v > 0.05 && v < 0.95) ? v : fallback;
            };
            layout.boardFraction = sane(doc.NumAt(L"boardFraction", layout.boardFraction), layout.boardFraction);
            layout.treeFraction = sane(doc.NumAt(L"treeFraction", layout.treeFraction), layout.treeFraction);
            return layout;
        }

        // The settings.json document: {"version":1,"settings":{...}}.
        //   settings - the settings.
        //   returns  - the document.
        // Throws std::bad_alloc only.
        json::Value AppSettingsDocument(const AppSettings& settings)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            root.Set(L"settings", ToJson(settings));
            return root;
        }

        // The settings a parsed settings.json holds (defaults for a missing "settings" object or field).
        //   doc     - the parsed document.
        //   returns - the settings.
        // Throws std::bad_alloc only.
        AppSettings AppSettingsFromDocument(const json::Value& doc)
        {
            AppSettings s; // defaults stand in for a missing/corrupt file or field
            if (const auto* o = doc.Find(L"settings"); o && o->type == json::Value::Type::Obj)
            {
                s = AppSettingsFromJson(*o);
            }
            return s;
        }

        // A windows\<id>.json document: {"version":1,"window":{...}}.
        //   record  - the window record.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value WindowRecordDocument(const WindowRecord& record)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            root.Set(L"window", ToJson(record));
            return root;
        }

        // The window record a parsed windows\<id>.json holds (an empty record without a "window" object).
        //   doc     - the parsed document.
        //   returns - the record.
        // Throws std::bad_alloc only.
        WindowRecord WindowRecordFromDocument(const json::Value& doc)
        {
            WindowRecord w;
            if (const auto* o = doc.Find(L"window"); o && o->type == json::Value::Type::Obj)
            {
                w = WindowRecordFromJson(*o);
            }
            return w;
        }
    }

    std::wstring SerializeOpenWindows(const std::vector<std::wstring>& windowIds)
    {
        return json::Dump(OpenWindowsDocument(windowIds));
    }

    std::vector<std::wstring> DeserializeOpenWindows(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return OpenWindowsFromDocument(*parsed);
    }

    std::wstring SerializeLayout(const ManagerLayout& layout)
    {
        return json::Dump(LayoutDocument(layout));
    }

    ManagerLayout DeserializeLayout(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return ManagerLayout{}; // defaults stand in for a missing/corrupt file
        }
        return LayoutFromDocument(*parsed);
    }

    std::wstring SerializeAppSettings(const AppSettings& settings)
    {
        return json::Dump(AppSettingsDocument(settings));
    }

    AppSettings DeserializeAppSettings(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return AppSettings{}; // defaults stand in for a missing/corrupt file
        }
        return AppSettingsFromDocument(*parsed);
    }

    std::wstring SerializeWindowRecord(const WindowRecord& record)
    {
        return json::Dump(WindowRecordDocument(record));
    }

    WindowRecord DeserializeWindowRecord(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return WindowRecord{};
        }
        return WindowRecordFromDocument(*parsed);
    }

    json::Value OpenWindowsRoundTrip(const json::Value& disk)
    {
        return OpenWindowsDocument(OpenWindowsFromDocument(disk));
    }

    json::Value LayoutRoundTrip(const json::Value& disk)
    {
        return LayoutDocument(LayoutFromDocument(disk));
    }

    json::Value AppSettingsRoundTrip(const json::Value& disk)
    {
        return AppSettingsDocument(AppSettingsFromDocument(disk));
    }

    json::Value WindowRecordRoundTrip(const json::Value& disk)
    {
        return WindowRecordDocument(WindowRecordFromDocument(disk));
    }

    // ---- the state-file guard (StateFileGuard.h; PERSISTENCE.md "Unreadable state files") ----

    namespace
    {
        // A larger "state file" is not one of ours (the biggest real one, a long-lived sessions.json, is ~10 MB), and
        // Utf8ToUtf16 takes an int length: refusing it keeps the read bounded and reports it as unreadable.
        constexpr uint64_t kMaxStateFileBytes = 512ull * 1024 * 1024;
        // The pause between two attempts of a read that hit a transient error (ReadStateFileUtf8).
        constexpr DWORD kStateReadRetryStepMs = 50;

        // What the guard knows about one path. Keyed by StateGuardKey(path).
        struct StateGuardEntry
        {
            bool stamped{ false }; // size + mtime hold a stamp of known-safe bytes (our write, a clean load, a kept copy)
            bool keepBeforeReplace{ false }; // a loader could not use the file: copy it before the first replace
            uint64_t size{ 0 };
            int64_t mtime{ 0 }; // FILETIME ticks of the last write
            uint64_t refusalLoggedTick{ 0 }; // GetTickCount64 of the last "NOT replaced" line (one per quiet window)
        };
        // Guards the two maps below. Held only for map access — never across file I/O or AppendStateLog, so a slow disk
        // or a 10 MB read on one thread never stalls another thread's save of a different file.
        std::mutex g_stateGuardMtx;
        std::unordered_map<std::wstring, StateGuardEntry> g_stateGuard;
        // Path key -> GetTickCount64 of the start of its current "unreadable" episode (ReadStateFileUtf8's quiet window).
        std::unordered_map<std::wstring, uint64_t> g_stateUnreadableSince;

        // The map key for a path: lower-cased (Windows compares paths case-insensitively), separators as written —
        // every caller builds its paths the same way (AgentmasterStateDir() + "\\<leaf>").
        //   path    - the file path.
        //   returns - the key.
        // Throws std::bad_alloc only.
        std::wstring StateGuardKey(const std::wstring& path)
        {
            std::wstring key = path;
            if (!key.empty())
            {
                ::CharLowerBuffW(key.data(), static_cast<DWORD>(key.size()));
            }
            return key;
        }

        // Stat a state file: does it exist, and its size + last-write time.
        //   path   - the file.
        //   size   - receives the size in bytes (0 when missing).
        //   mtime  - receives the last-write FILETIME as ticks (0 when missing).
        //   exists - receives whether the file exists.
        //   error  - receives the Win32 error of a failed stat (0 when the stat answered, missing included).
        //   returns - false only when the stat itself failed for another reason than "not found" (access denied on the
        //             folder, a device error); the outputs then mean nothing but `error`.
        // Never throws.
        bool StatStateFile(const std::wstring& path, uint64_t& size, int64_t& mtime, bool& exists, DWORD& error) noexcept
        {
            size = 0;
            mtime = 0;
            exists = false;
            error = 0;
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
            {
                const DWORD e = ::GetLastError();
                if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND)
                {
                    return true; // answered: no such file
                }
                error = e;
                return false;
            }
            exists = true;
            size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            mtime = static_cast<int64_t>((static_cast<uint64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime);
            return true;
        }

        // True when `text` holds nothing but JSON whitespace (an empty file has nothing to lose).
        //   text    - the file's text.
        //   returns - whether every character is ' ', '\t', '\r' or '\n'.
        // Never throws.
        bool IsBlankStateText(std::wstring_view text) noexcept
        {
            for (const wchar_t c : text)
            {
                if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
                {
                    return false;
                }
            }
            return true;
        }

        // "yyyyMMdd-HHmmss" in local time — the stamp of a kept copy and of a recovery folder (the installer's
        // set-aside names use the same shape).
        //   returns - the stamp.
        // Throws std::bad_alloc only.
        std::wstring LocalStampForStateCopy()
        {
            SYSTEMTIME st{};
            ::GetLocalTime(&st);
            wchar_t buf[32]{};
            ::swprintf_s(buf, L"%04u%02u%02u-%02u%02u%02u", static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth), static_cast<unsigned>(st.wDay),
                         static_cast<unsigned>(st.wHour), static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
            return buf;
        }

        // A short, readable meaning for the Win32 errors a state-file read meets, for the log lines.
        //   error   - the GetLastError value.
        //   returns - "<number>" plus a word for the common ones.
        // Throws std::bad_alloc only.
        std::wstring DescribeStateFileError(DWORD error)
        {
            std::wstring out = std::to_wstring(error);
            switch (error)
            {
            case ERROR_SHARING_VIOLATION:
                out += L", another program has it open";
                break;
            case ERROR_LOCK_VIOLATION:
                out += L", another program has it locked";
                break;
            case ERROR_ACCESS_DENIED:
                out += L", access denied";
                break;
            case ERROR_FILE_TOO_LARGE:
                out += L", too large for a state file";
                break;
            default:
                break;
            }
            return out;
        }
    }

    StateFileRead ReadStateFileUtf8(const std::wstring& path, unsigned retryBudgetMs) noexcept
    {
        StateFileRead result;
        try
        {
            const std::wstring key = StateGuardKey(path);
            // Inside a recent failure episode: one attempt, and no new log line (the episode's first failure logged).
            bool quiet = false;
            {
                std::lock_guard lk{ g_stateGuardMtx };
                if (const auto it = g_stateUnreadableSince.find(key); it != g_stateUnreadableSince.end())
                {
                    quiet = ::GetTickCount64() - it->second < kStateUnreadableQuietMs;
                }
            }
            const uint64_t deadline = ::GetTickCount64() + (quiet ? 0 : retryBudgetMs);
            DWORD error = 0;
            for (;;)
            {
                // FILE_SHARE_DELETE as well: a reader must never be the reason a writer's atomic rename fails.
                const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    error = ::GetLastError();
                    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
                    {
                        // Missing is the truth for a fresh profile — and it ends any unreadable episode.
                        std::lock_guard lk{ g_stateGuardMtx };
                        g_stateUnreadableSince.erase(key);
                        result.status = StateFileStatus::Missing;
                        return result;
                    }
                }
                else
                {
                    std::string bytes;
                    bool readOk = true;
                    LARGE_INTEGER size{};
                    if (!::GetFileSizeEx(h, &size))
                    {
                        readOk = false;
                        error = ::GetLastError();
                    }
                    else if (size.QuadPart < 0 || static_cast<uint64_t>(size.QuadPart) > kMaxStateFileBytes)
                    {
                        readOk = false;
                        error = ERROR_FILE_TOO_LARGE;
                    }
                    else
                    {
                        bytes.resize(static_cast<size_t>(size.QuadPart));
                        size_t off = 0;
                        while (off < bytes.size())
                        {
                            DWORD got = 0;
                            if (!::ReadFile(h, bytes.data() + off, static_cast<DWORD>(bytes.size() - off), &got, nullptr))
                            {
                                readOk = false;
                                error = ::GetLastError();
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
                    if (readOk)
                    {
                        // A UTF-8 BOM (an editor's, or Windows PowerShell 5.1's "-Encoding UTF8") is not part of the
                        // JSON; MultiByteToWideChar would hand it on as U+FEFF.
                        if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB &&
                            static_cast<unsigned char>(bytes[2]) == 0xBF)
                        {
                            bytes.erase(0, 3);
                        }
                        {
                            std::lock_guard lk{ g_stateGuardMtx };
                            g_stateUnreadableSince.erase(key);
                        }
                        result.status = StateFileStatus::Read;
                        result.text = Utf8ToUtf16(bytes);
                        return result;
                    }
                }
                // Only errors that clear by themselves are worth waiting for: a sharing or lock violation (an antivirus
                // scan, a backup), and access denied (a file being replaced reads as "delete pending" for an instant;
                // a real ACL denial just spends the budget once per quiet window).
                const bool transient = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_ACCESS_DENIED;
                if (!transient || ::GetTickCount64() + kStateReadRetryStepMs > deadline)
                {
                    break;
                }
                ::Sleep(kStateReadRetryStepMs);
            }
            result.status = StateFileStatus::Unreadable;
            result.error = error;
            // Agentmaster (PERSISTENCE.md §15/§16): whoever asked now holds NOTHING in place of this file's content (a loader
            // returns its defaults, a read-modify-write its empty start), and the guard is the last thing between that and the
            // file. PrepareStateFileReplace refuses while the file stays unreadable — but a lock that ENDS before the caller's
            // save (an antivirus scan, a sync client, a backup) let the save find a readable, valid file and replace it, with no
            // copy: the user's settings, colors or presets gone for the caller's defaults. The mark makes that first replace
            // keep a copy of whatever the file then holds ("<name>.could-not-read-<stamp>"), as the startup fleet read already
            // did for sessions.json. One mark per read: a file that stays locked costs one copy when it is next replaced.
            MarkStateFileKeepBeforeReplace(path);
            bool firstOfEpisode = false;
            {
                std::lock_guard lk{ g_stateGuardMtx };
                const uint64_t now = ::GetTickCount64();
                const auto it = g_stateUnreadableSince.find(key);
                if (it == g_stateUnreadableSince.end() || now - it->second >= kStateUnreadableQuietMs)
                {
                    g_stateUnreadableSince[key] = now;
                    firstOfEpisode = true;
                }
            }
            if (firstOfEpisode)
            {
                AppendStateLog(L"hooks.log", L"[persist-read-fail] " + path + L" could not be read (error " + DescribeStateFileError(error) +
                                                 L"): it reads as nothing saved, and no save replaces it until it can be read\n");
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: "unreadable" — the caller reads nothing, and the guard refuses to replace the file; the
            // keep mark (as on the main path above) makes its first replace keep a copy once the file can be read.
            Agentmaster::LogSwallowedException(L"ReadStateFileUtf8");
            result.status = StateFileStatus::Unreadable;
            result.text.clear();
            MarkStateFileKeepBeforeReplace(path);
        }
        return result;
    }

    std::wstring KeepStateFileCopy(const std::wstring& path, std::wstring_view reason) noexcept
    {
        try
        {
            const std::wstring stamp = LocalStampForStateCopy();
            // One copy per second normally; "-2", "-3", ... only when two land in the same second.
            for (int n = 1; n <= 99; ++n)
            {
                const std::wstring copy = path + L".could-not-read-" + stamp + (n > 1 ? (L"-" + std::to_wstring(n)) : std::wstring{});
                if (::CopyFileW(path.c_str(), copy.c_str(), TRUE /* never overwrite an earlier copy */))
                {
                    const size_t slash = copy.find_last_of(L"\\/");
                    AppendStateLog(L"hooks.log", L"[persist-guard] kept a copy of " + path + L" as " + (slash == std::wstring::npos ? copy : copy.substr(slash + 1)) +
                                                     L" (" + std::wstring{ reason } + L")\n");
                    return copy;
                }
                const DWORD e = ::GetLastError();
                if (e != ERROR_FILE_EXISTS && e != ERROR_ALREADY_EXISTS)
                {
                    AppendStateLog(L"hooks.log", L"[persist-guard] could not keep a copy of " + path + L" (error " + DescribeStateFileError(e) + L")\n");
                    return {};
                }
            }
            AppendStateLog(L"hooks.log", L"[persist-guard] could not keep a copy of " + path + L" (99 copies already carry this second's stamp)\n");
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"KeepStateFileCopy"); // Rule #18. Recovery: "no copy" — the caller refuses the replace
        }
        return {};
    }

    bool PrepareStateFileReplace(const std::wstring& path) noexcept
    {
        try
        {
            uint64_t size = 0;
            int64_t mtime = 0;
            bool exists = false;
            DWORD statError = 0;
            const std::wstring key = StateGuardKey(path);
            // One "NOT replaced" line per quiet window per path: a file that stays unreadable is met by every save
            // (SaveSessions runs on every registry notify), and hooks.log needs the fact once, not a flood.
            const auto refuse = [&](const std::wstring& why) {
                bool log = false;
                {
                    std::lock_guard lk{ g_stateGuardMtx };
                    auto& e = g_stateGuard[key];
                    const uint64_t now = ::GetTickCount64();
                    if (e.refusalLoggedTick == 0 || now - e.refusalLoggedTick >= kStateUnreadableQuietMs)
                    {
                        e.refusalLoggedTick = now;
                        log = true;
                    }
                }
                if (log)
                {
                    AppendStateLog(L"hooks.log", L"[persist-guard] " + path + L" NOT replaced: " + why + L"; it keeps its bytes, and the write is retried at the next save\n");
                }
                return false;
            };
            if (!StatStateFile(path, size, mtime, exists, statError))
            {
                // Nothing proves the file can be read, so its bytes can neither be checked nor kept: never replace blind.
                return refuse(L"it could not be looked at (error " + DescribeStateFileError(statError) + L")");
            }
            if (!exists)
            {
                // A first write: there is nothing to keep, and any earlier mark is moot.
                std::lock_guard lk{ g_stateGuardMtx };
                g_stateGuard.erase(key);
                return true;
            }
            bool keep = false;
            {
                std::lock_guard lk{ g_stateGuardMtx };
                if (const auto it = g_stateGuard.find(key); it != g_stateGuard.end())
                {
                    if (it->second.keepBeforeReplace)
                    {
                        keep = true;
                    }
                    else if (it->second.stamped && it->second.size == size && it->second.mtime == mtime)
                    {
                        return true; // the steady state: the file is still what this process last wrote or loaded
                    }
                }
            }
            // First replace in this process, or someone else changed the file since: look at what it holds now.
            const StateFileRead now = ReadStateFileUtf8(path);
            if (now.status == StateFileStatus::Missing)
            {
                return true; // deleted between the stat and the read: nothing to keep
            }
            if (now.status == StateFileStatus::Unreadable)
            {
                return refuse(L"it exists but could not be read (error " + DescribeStateFileError(now.error) + L"), so its content could not be checked or kept");
            }
            std::wstring reason;
            if (keep)
            {
                reason = L"Agentmaster could not use it when it started, so what replaces it did not come from it";
            }
            else if (!IsBlankStateText(now.text) && !json::Parse(now.text))
            {
                reason = L"its content is not valid JSON, so it read as nothing saved";
            }
            if (!reason.empty() && KeepStateFileCopy(path, reason).empty())
            {
                return refuse(L"a copy of it could not be kept first");
            }
            // Judged: fine as it is, or kept. Stamp it so the next check is one stat, and drop the keep mark so the
            // copy is made once.
            std::lock_guard lk{ g_stateGuardMtx };
            auto& e = g_stateGuard[key];
            e.keepBeforeReplace = false;
            e.stamped = true;
            e.size = size;
            e.mtime = mtime;
            return true;
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"PrepareStateFileReplace"); // Rule #18. Recovery: refuse — the file keeps its bytes
            return false;
        }
    }

    void MarkStateFileSafeToReplace(const std::wstring& path) noexcept
    {
        try
        {
            uint64_t size = 0;
            int64_t mtime = 0;
            bool exists = false;
            DWORD statError = 0;
            const bool statOk = StatStateFile(path, size, mtime, exists, statError);
            const std::wstring key = StateGuardKey(path);
            std::lock_guard lk{ g_stateGuardMtx };
            if (!statOk || !exists)
            {
                // No stamp to keep: the next replace judges the file again (a missing one needs no judging).
                g_stateGuard.erase(key);
                return;
            }
            auto& e = g_stateGuard[key];
            e.stamped = true;
            e.keepBeforeReplace = false;
            e.size = size;
            e.mtime = mtime;
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"MarkStateFileSafeToReplace"); // Rule #18. Recovery: no stamp — the next replace re-reads the file
        }
    }

    void MarkStateFileKeepBeforeReplace(const std::wstring& path) noexcept
    {
        try
        {
            const std::wstring key = StateGuardKey(path);
            std::lock_guard lk{ g_stateGuardMtx };
            auto& e = g_stateGuard[key];
            e.keepBeforeReplace = true;
            e.stamped = false;
        }
        catch (...)
        {
            // Rule #18. Recovery: no mark — the guard still refuses an unreadable file and keeps an unparseable one.
            Agentmaster::LogSwallowedException(L"MarkStateFileKeepBeforeReplace");
        }
    }

    void ResetStateFileGuardForTests() noexcept
    {
        try
        {
            std::lock_guard lk{ g_stateGuardMtx };
            g_stateGuard.clear();
            g_stateUnreadableSince.clear();
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"ResetStateFileGuardForTests"); // Rule #18 (a test seam; the lock cannot really fail)
        }
    }

    // ---- version compatibility of the state documents (PERSISTENCE.md §17; StateCompat.h + StateBackups.h) ----

    namespace
    {
        // How often a state file's shadow is refreshed after the run's first write of it: once a minute, every 5 minutes
        // for a document over 256 K characters (a long-lived sessions.json is ~10 MB). The shadow only feeds the
        // older-writer repair, so a few minutes behind costs at most that much of a member an older build drops; the
        // last window's close brings every pending one up to date (FlushStateShadows).
        constexpr uint64_t kShadowIntervalMs = 60'000;
        constexpr uint64_t kShadowIntervalLargeMs = 300'000;
        constexpr size_t kShadowLargeChars = 256 * 1024;

        // What the compatibility layer knows about one state file. Keyed by StateGuardKey(path).
        struct StateDocEntry
        {
            // The residue judgment: what this build would lose by saving over the file, valid while the file's size and
            // time are still (size, mtime) — after our own write, the residue that write carried.
            bool judged{ false };
            uint64_t size{ 0 };
            int64_t mtime{ 0 };
            bool newerFormat{ false }; // its root "version" is newer than the one this build writes: never written
            double diskVersion{ 0 }; // that version, for the log line
            bool newerFormatLogged{ false }; // the "NOT written" line was logged (once per file per process)
            std::shared_ptr<const StateCompat::ResidueNode> residue; // null = nothing this build would lose
            // The shadow (StateBackups.h ShadowPathFor), set at the file's first write in this process.
            bool shadowResolved{ false };
            std::wstring mainPath; // the file, as its saver names it (FlushStateShadows copies from it)
            std::wstring shadowPath; // "" = none (a file outside the profile)
            uint64_t shadowTick{ 0 }; // GetTickCount64 of the last shadow write attempt (0 = none this run)
            bool shadowPending{ false }; // a write since that attempt is not in the shadow yet
            uint64_t writtenSize{ 0 }; // the file's size and time right after our last write: FlushStateShadows copies
            int64_t writtenMtime{ 0 }; // the file only while it still holds exactly that write
            bool shadowFailLogged{ false }; // the "[persist-shadow] could not write" line was logged (once per file per process)
        };
        // Guards the maps and the set below. Held only for map access — never across file I/O, a parse or AppendStateLog.
        std::mutex g_stateDocMtx;
        // The profiles whose repair snapshot this process took (RepairOneStateFile): one snapshot per run and profile, shared
        // by the engine's repair and the Telegram bot's (RepairStateFileWrittenByOlderBuild).
        std::set<std::wstring> g_repairSnapshotProfiles;
        // Whether a repair snapshot copies the session store in the background (StateBackups.h SnapshotProfileState): true in
        // the app; the harness turns it off (SetStateRepairSnapshotsInBackground) so a snapshot is complete when it returns.
        std::atomic<bool> g_repairSnapshotInBackground{ true };
        std::unordered_map<std::wstring, StateDocEntry> g_stateDocs;
        // One save of a file at a time (WriteStateDocumentIn): the residue applied by one save must be the one its write
        // replaced. shared_ptr, so a lock handed out stays valid while the map grows.
        std::unordered_map<std::wstring, std::shared_ptr<std::mutex>> g_stateDocWriteLocks;

        // The lock that serializes the saves of one state file.
        //   key     - StateGuardKey of the file.
        //   returns - the file's lock (created on first use).
        // Throws std::bad_alloc only.
        std::shared_ptr<std::mutex> StateDocWriteLock(const std::wstring& key)
        {
            std::lock_guard lk{ g_stateDocMtx };
            auto& slot = g_stateDocWriteLocks[key];
            if (!slot)
            {
                slot = std::make_shared<std::mutex>();
            }
            return slot;
        }

        // This build's writer stamp (StateCompat.h WriterStamp), built once per process: the package identity it reads
        // cannot change while the process runs.
        //   returns - the stamp object.
        // Throws std::bad_alloc only (the next call tries again).
        const json::Value& OwnWriterStamp()
        {
            static const json::Value stamp = [] {
                const auto w = StateBackups::CurrentWriter();
                return StateCompat::WriterStamp(w.version.empty() ? std::wstring{ L"0.0.0.0" } : w.version, w.install.empty() ? std::wstring{ L"unknown" } : w.install);
            }();
            return stamp;
        }

        // How a state file reads to this build right now: the residue its round trip loses, and whether its format is newer.
        struct StateDocJudgment
        {
            bool cacheable{ false }; // the judgment describes the file's current bytes (false: unreadable — judge again next time)
            bool newerFormat{ false };
            double diskVersion{ 0 };
            std::shared_ptr<const StateCompat::ResidueNode> residue;
        };

        // Judge a state file: read and parse it, run the type's round trip over it with the loader's lookups observed
        // (StateCompat.h LookedKeys), and extract what the round trip loses.
        //   path        - the state file.
        //   fresh       - the document about to be written (only its root "version" is read: the format guard).
        //   roundTrip   - the file type's round trip.
        //   keepDropped - see PrepareStateDocument.
        //   returns     - the judgment. A file that is missing, not JSON, or not a JSON object holds nothing to keep (text
        //                 that is not JSON is kept aside by the state-file guard; valid JSON that is not an object is marked
        //                 for it here, since no Agentmaster build writes one); an unreadable one is not cacheable.
        // Throws std::bad_alloc only.
        StateDocJudgment JudgeStateFile(const std::wstring& path, const json::Value& fresh, StateRoundTrip roundTrip, bool keepDropped)
        {
            StateDocJudgment j;
            const StateFileRead read = ReadStateFileUtf8(path);
            if (read.status == StateFileStatus::Missing)
            {
                j.cacheable = true;
                return j;
            }
            if (read.status != StateFileStatus::Read)
            {
                return j; // the guard refuses to replace it while it stays unreadable, and keeps a copy once it reads
            }
            j.cacheable = true;
            const auto disk = json::Parse(read.text);
            if (!disk)
            {
                return j;
            }
            if (disk->type != json::Value::Type::Obj)
            {
                // Valid JSON, but no document of ours (an array, a number): the guard only checks that the text parses, so
                // without this mark it would replace whatever this is without a copy.
                MarkStateFileKeepBeforeReplace(path);
                return j;
            }
            j.newerFormat = StateCompat::FormatIsNewer(*disk, fresh);
            j.diskVersion = disk->NumAt(StateCompat::kVersionKey);
            StateCompat::LookedKeys looked;
            json::Value rt;
            {
                // Exactly the loader's run over THIS parsed document: the evidence is keyed by its objects' addresses.
                StateCompat::ObserveLookups observe{ looked };
                rt = roundTrip(*disk);
            }
            // Incomplete evidence (an allocation failed while recording) would drop a member the loader never asked for:
            // keep every unwritten member instead, as if nothing had been observed.
            auto residue = StateCompat::ExtractResidue(*disk, rt, keepDropped, looked.Complete() ? &looked : nullptr);
            if (!residue.empty())
            {
                j.residue = std::make_shared<const StateCompat::ResidueNode>(std::move(residue));
            }
            return j;
        }

        // Write a shadow whole: its folder is created, then a temp sibling is written and renamed over it, so a reader sees
        // the old shadow or the new one, never a torn one. Shadows are OUR copies, outside the state-file guard.
        //   shadowPath - the shadow file.
        //   text       - the document text (written as UTF-8).
        //   returns    - 0 on success, else the Win32 error.
        // Never throws.
        DWORD WriteShadowFile(const std::wstring& shadowPath, std::wstring_view text) noexcept
        {
            try
            {
                std::error_code ec;
                std::filesystem::create_directories(std::filesystem::path{ shadowPath }.parent_path(), ec);
                const auto bytes = Utf16ToUtf8(text);
                const std::wstring tmp = shadowPath + L".tmp." + std::to_wstring(::GetCurrentThreadId());
                const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    return ::GetLastError();
                }
                DWORD wrote = 0;
                const BOOL ok = bytes.empty() ? TRUE : ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
                const DWORD writeError = ok ? 0 : ::GetLastError();
                ::CloseHandle(h);
                if (!ok || wrote != bytes.size())
                {
                    ::DeleteFileW(tmp.c_str());
                    return writeError ? writeError : ERROR_WRITE_FAULT;
                }
                if (!::MoveFileExW(tmp.c_str(), shadowPath.c_str(), MOVEFILE_REPLACE_EXISTING))
                {
                    const DWORD moveError = ::GetLastError();
                    ::DeleteFileW(tmp.c_str());
                    return moveError;
                }
                return 0;
            }
            catch (...)
            {
                Agentmaster::LogSwallowedException(L"WriteShadowFile"); // Rule #18. Recovery: "not written" — the caller retries later
                return ERROR_OUTOFMEMORY;
            }
        }

        // The first characters of a state file, for the writer-stamp check (StateCompat.h TextStartsWithWriterStamp): the
        // repair looks at every file that has a shadow at every start, and a stamped 10 MB sessions.json must not cost a
        // whole read for it.
        //   path    - the file.
        //   bytes   - how many bytes to read at most.
        //   returns - the head as UTF-16 ("" when the file cannot be opened or read); a character cut at the end decodes
        //             as U+FFFD, which the check never reaches.
        // Never throws.
        std::wstring ReadStateFileHead(const std::wstring& path, DWORD bytes) noexcept
        {
            try
            {
                const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                               FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h == INVALID_HANDLE_VALUE)
                {
                    return {};
                }
                std::string head(bytes, '\0');
                DWORD got = 0;
                if (!::ReadFile(h, head.data(), bytes, &got, nullptr))
                {
                    got = 0;
                }
                ::CloseHandle(h);
                head.resize(got);
                return Utf8ToUtf16(head);
            }
            catch (...)
            {
                // Rule #18. Recovery: "" — the caller reads the whole file instead, which only costs time.
                Agentmaster::LogSwallowedException(L"ReadStateFileHead");
                return {};
            }
        }

        // Copy a state file over its shadow (FlushStateShadows): to a temp sibling first, then renamed over it.
        //   mainPath   - the state file.
        //   shadowPath - its shadow.
        //   returns    - 0 on success, else the Win32 error.
        // Never throws.
        DWORD CopyFileToShadow(const std::wstring& mainPath, const std::wstring& shadowPath) noexcept
        {
            try
            {
                std::error_code ec;
                std::filesystem::create_directories(std::filesystem::path{ shadowPath }.parent_path(), ec);
                const std::wstring tmp = shadowPath + L".tmp." + std::to_wstring(::GetCurrentThreadId());
                if (!::CopyFileW(mainPath.c_str(), tmp.c_str(), FALSE))
                {
                    return ::GetLastError();
                }
                if (!::MoveFileExW(tmp.c_str(), shadowPath.c_str(), MOVEFILE_REPLACE_EXISTING))
                {
                    const DWORD moveError = ::GetLastError();
                    ::DeleteFileW(tmp.c_str());
                    return moveError;
                }
                return 0;
            }
            catch (...)
            {
                Agentmaster::LogSwallowedException(L"CopyFileToShadow"); // Rule #18. Recovery: the shadow stays as it was
                return ERROR_OUTOFMEMORY;
            }
        }
    }

    std::optional<PreparedStateDocument> PrepareStateDocument(const std::wstring& path, json::Value fresh, StateRoundTrip roundTrip, bool keepDroppedElements)
    {
        uint64_t size = 0;
        int64_t mtime = 0;
        bool exists = false;
        DWORD statError = 0;
        const bool statOk = StatStateFile(path, size, mtime, exists, statError);
        const std::wstring key = StateGuardKey(path);
        std::shared_ptr<const StateCompat::ResidueNode> residue;
        bool newerFormat = false;
        double diskVersion = 0;
        bool known = false;
        if (statOk && !exists)
        {
            known = true; // a first write: nothing on disk to keep
        }
        else if (statOk)
        {
            std::lock_guard lk{ g_stateDocMtx };
            if (const auto it = g_stateDocs.find(key); it != g_stateDocs.end() && it->second.judged && it->second.size == size && it->second.mtime == mtime)
            {
                // The steady state: the file is still what this process last wrote or judged.
                residue = it->second.residue;
                newerFormat = it->second.newerFormat;
                diskVersion = it->second.diskVersion;
                known = true;
            }
        }
        if (!known && statOk)
        {
            const StateDocJudgment j = JudgeStateFile(path, fresh, roundTrip, keepDroppedElements);
            residue = j.residue;
            newerFormat = j.newerFormat;
            diskVersion = j.diskVersion;
            if (j.cacheable)
            {
                // Recorded under the stamp seen BEFORE the read: a write that landed in between moved the stamp again, so
                // the next save judges again — never a stale judgment under a fresh stamp.
                std::lock_guard lk{ g_stateDocMtx };
                auto& e = g_stateDocs[key];
                e.judged = true;
                e.size = size;
                e.mtime = mtime;
                e.residue = residue;
                e.newerFormat = newerFormat;
                e.diskVersion = diskVersion;
            }
        }
        // statOk false: nothing can look at the file, and the state-file guard refuses the write for the same reason; the
        // document is prepared without a residue, which that refusal makes moot.
        if (newerFormat)
        {
            bool log = false;
            {
                std::lock_guard lk{ g_stateDocMtx };
                auto& e = g_stateDocs[key];
                if (!e.newerFormatLogged)
                {
                    e.newerFormatLogged = true;
                    log = true;
                }
            }
            if (log)
            {
                AppendStateLog(L"hooks.log", L"[persist-guard] " + path + L" NOT written: its format (version " + std::to_wstring(static_cast<long long>(diskVersion)) +
                                                 L") is newer than the one this build writes (version " +
                                                 std::to_wstring(static_cast<long long>(fresh.NumAt(StateCompat::kVersionKey))) +
                                                 L"), so a newer Agentmaster wrote it; this build's changes to it are not saved, and the newer build finds the file as it left it\n");
            }
            return std::nullopt;
        }
        PreparedStateDocument out;
        if (residue)
        {
            auto carried = StateCompat::ApplyResidue(fresh, *residue);
            if (!carried.empty())
            {
                out.carried = std::make_shared<const StateCompat::ResidueNode>(std::move(carried));
            }
        }
        StateCompat::SetWriterStamp(fresh, OwnWriterStamp());
        out.text = json::Dump(fresh);
        return out;
    }

    void PrimeStateDocument(const std::wstring& path, StateRoundTrip roundTrip, bool keepDroppedElements) noexcept
    {
        try
        {
            uint64_t size = 0;
            int64_t mtime = 0;
            bool exists = false;
            DWORD statError = 0;
            if (!roundTrip || !StatStateFile(path, size, mtime, exists, statError) || !exists)
            {
                return; // nothing to judge (a missing file costs a save nothing either)
            }
            const std::wstring key = StateGuardKey(path);
            {
                std::lock_guard lk{ g_stateDocMtx };
                if (const auto it = g_stateDocs.find(key); it != g_stateDocs.end() && it->second.judged && it->second.size == size && it->second.mtime == mtime)
                {
                    return; // a save judged it already
                }
            }
            // The format guard compares with the version this build writes: its template's (the round trip of an empty object).
            const StateDocJudgment j = JudgeStateFile(path, roundTrip(json::Value::MkObj()), roundTrip, keepDroppedElements);
            if (!j.cacheable)
            {
                return;
            }
            std::lock_guard lk{ g_stateDocMtx };
            auto& e = g_stateDocs[key];
            if (e.judged && e.size == size && e.mtime == mtime)
            {
                return; // a save got there meanwhile (its judgment, or the residue its write carried, is at least as current)
            }
            // Recorded under the stamp seen BEFORE the read, as PrepareStateDocument records its own: never a judgment under a
            // stamp it was not made from. Should a save have written the file meanwhile, this replaces that save's entry with an
            // older stamp, and the next save, finding the file's stamp different, judges it again — a cost, never a wrong residue.
            e.judged = true;
            e.size = size;
            e.mtime = mtime;
            e.residue = j.residue;
            e.newerFormat = j.newerFormat;
            e.diskVersion = j.diskVersion;
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"PrimeStateDocument"); // Rule #18. Recovery: the first save judges the file itself
        }
    }

    void NoteStateDocumentWritten(const std::wstring& path, const PreparedStateDocument& written) noexcept
    {
        try
        {
            NoteStateDocumentWrittenIn(AgentmasterStateDir(), path, written);
        }
        catch (...)
        {
            // Rule #18. Recovery: nothing recorded — the next save judges the file again, and the shadow waits for it.
            Agentmaster::LogSwallowedException(L"NoteStateDocumentWritten");
        }
    }

    void NoteStateDocumentWrittenIn(const std::wstring& profileDir, const std::wstring& path, const PreparedStateDocument& written) noexcept
    {
        try
        {
            uint64_t size = 0;
            int64_t mtime = 0;
            bool exists = false;
            DWORD statError = 0;
            const bool statOk = StatStateFile(path, size, mtime, exists, statError) && exists;
            const std::wstring key = StateGuardKey(path);
            const uint64_t now = ::GetTickCount64();
            std::wstring shadowPath;
            bool writeShadow = false;
            {
                std::lock_guard lk{ g_stateDocMtx };
                auto& e = g_stateDocs[key];
                if (statOk)
                {
                    // The file now holds `written`: its residue is what the text carries, under the stamp of this write.
                    e.judged = true;
                    e.size = size;
                    e.mtime = mtime;
                    e.residue = written.carried;
                    e.newerFormat = false;
                }
                else
                {
                    e.judged = false; // nothing to stamp: the next save judges the file again
                }
                if (!e.shadowResolved)
                {
                    e.shadowResolved = true;
                    e.mainPath = path;
                    e.shadowPath = StateBackups::ShadowPathFor(profileDir, path);
                }
                if (!e.shadowPath.empty() && statOk)
                {
                    const uint64_t interval = written.text.size() > kShadowLargeChars ? kShadowIntervalLargeMs : kShadowIntervalMs;
                    if (e.shadowTick == 0 || now - e.shadowTick >= interval)
                    {
                        writeShadow = true;
                        e.shadowTick = now;
                        e.shadowPending = false;
                        shadowPath = e.shadowPath;
                    }
                    else
                    {
                        e.shadowPending = true;
                        e.writtenSize = size;
                        e.writtenMtime = mtime;
                    }
                }
            }
            if (!writeShadow)
            {
                return;
            }
            if (const DWORD error = WriteShadowFile(shadowPath, written.text); error != 0)
            {
                bool log = false;
                {
                    // Pending again: FlushStateShadows or a save after the throttle tries once more.
                    std::lock_guard lk{ g_stateDocMtx };
                    auto& e = g_stateDocs[key];
                    e.shadowPending = true;
                    e.writtenSize = size;
                    e.writtenMtime = mtime;
                    if (!e.shadowFailLogged)
                    {
                        e.shadowFailLogged = true;
                        log = true;
                    }
                }
                if (log)
                {
                    AppendStateLog(L"hooks.log", L"[persist-shadow] could not write " + shadowPath + L" (error " + DescribeStateFileError(error) +
                                                     L"): an older Agentmaster's save of " + path +
                                                     L" could not be repaired from it; tried again after the next save's throttle\n");
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the cache keeps its previous judgment, whose stamp no longer matches the file, so the next
            // save judges the file again; the shadow waits for a later save.
            Agentmaster::LogSwallowedException(L"NoteStateDocumentWrittenIn");
        }
    }

    bool WriteStateDocument(const std::wstring& path, json::Value fresh, StateRoundTrip roundTrip, bool keepDroppedElements)
    {
        return WriteStateDocumentIn(AgentmasterStateDir(), path, std::move(fresh), roundTrip, keepDroppedElements);
    }

    bool WriteStateDocumentIn(const std::wstring& profileDir, const std::wstring& path, json::Value fresh, StateRoundTrip roundTrip, bool keepDroppedElements)
    {
        // One save of the file at a time: the residue a save applies must be the one its write replaces, and the residue it
        // records must be the one the file then holds. Two threads saving one file used to race only on which rename won.
        const auto lock = StateDocWriteLock(StateGuardKey(path));
        std::lock_guard serialize{ *lock };
        auto prepared = PrepareStateDocument(path, std::move(fresh), roundTrip, keepDroppedElements);
        if (!prepared)
        {
            return false; // the format guard refused (logged once per file)
        }
        if (!WriteAllUtf8(path, prepared->text))
        {
            return false; // the state-file guard refused, or the write failed (logged there); the file keeps its bytes
        }
        NoteStateDocumentWrittenIn(profileDir, path, *prepared);
        return true;
    }

    void FlushStateShadows() noexcept
    {
        try
        {
            struct Pending
            {
                std::wstring key;
                std::wstring mainPath;
                std::wstring shadowPath;
                uint64_t size;
                int64_t mtime;
            };
            std::vector<Pending> pending;
            {
                std::lock_guard lk{ g_stateDocMtx };
                for (const auto& [key, e] : g_stateDocs)
                {
                    if (e.shadowPending && !e.shadowPath.empty())
                    {
                        pending.push_back(Pending{ key, e.mainPath, e.shadowPath, e.writtenSize, e.writtenMtime });
                    }
                }
            }
            for (const auto& p : pending)
            {
                uint64_t size = 0;
                int64_t mtime = 0;
                bool exists = false;
                DWORD statError = 0;
                if (!StatStateFile(p.mainPath, size, mtime, exists, statError) || !exists || size != p.size || mtime != p.mtime)
                {
                    continue; // changed since our write (another process, or our own later save): not this write to shadow
                }
                if (CopyFileToShadow(p.mainPath, p.shadowPath) != 0)
                {
                    continue; // stays pending; the shadow keeps the previous throttled write
                }
                std::lock_guard lk{ g_stateDocMtx };
                if (const auto it = g_stateDocs.find(p.key); it != g_stateDocs.end() && it->second.writtenSize == p.size && it->second.writtenMtime == p.mtime)
                {
                    // Only the write we copied is settled: a save that landed meanwhile stays pending.
                    it->second.shadowPending = false;
                    it->second.shadowTick = ::GetTickCount64();
                }
            }
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"FlushStateShadows"); // Rule #18. Recovery: the shadows stay at their throttled writes
        }
    }

    void ForgetStateDocument(const std::wstring& path) noexcept
    {
        try
        {
            const std::wstring key = StateGuardKey(path);
            std::lock_guard lk{ g_stateDocMtx };
            if (const auto it = g_stateDocs.find(key); it != g_stateDocs.end())
            {
                // The judgment only: the shadow bookkeeping stays (a pending shadow is still owed for our last write).
                it->second.judged = false;
                it->second.residue.reset();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the judgment stays — its stamp no longer matches a rewritten file, so it is judged anyway.
            Agentmaster::LogSwallowedException(L"ForgetStateDocument");
        }
    }

    void SetStateRepairSnapshotsInBackground(bool inBackground) noexcept
    {
        g_repairSnapshotInBackground.store(inBackground);
    }

    void ResetStateDocumentsForTests() noexcept
    {
        try
        {
            std::lock_guard lk{ g_stateDocMtx };
            g_stateDocs.clear();
            g_stateDocWriteLocks.clear();
            g_repairSnapshotProfiles.clear();
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"ResetStateDocumentsForTests"); // Rule #18 (a test seam; the lock cannot really fail)
        }
    }

    namespace
    {
        // One state document the older-writer repair looks at.
        struct RepairTarget
        {
            std::wstring path; // the file
            std::wstring rel; // its path relative to the profile, for the log
            StateRoundTrip roundTrip; // its type's round trip (its template is the round trip of an empty object)
            bool keepDropped; // see PrepareStateDocument
            const std::set<std::wstring, std::less<>>* neverRestore; // volatile members (StateCompat.h), or nullptr
        };

        // Take this run's repair snapshot of a profile, once (before its first repaired write): the files as the older build
        // left them, so even the repair can be undone by copying them back.
        //   profileDir - the profile folder.
        // Throws std::bad_alloc only (a failed snapshot is logged; the repair goes on — the shadows are copies too).
        void EnsureRepairSnapshot(const std::wstring& profileDir)
        {
            {
                std::lock_guard lk{ g_stateDocMtx };
                if (!g_repairSnapshotProfiles.insert(StateGuardKey(profileDir)).second)
                {
                    return;
                }
            }
            std::wstring summary;
            const std::wstring folder = StateBackups::SnapshotProfileState(
                profileDir,
                L"An older Agentmaster had saved state files without members it does not know. Before they were put back from the shadows (" + std::wstring{ StateBackups::kShadowFolder } +
                    L"\\), the files were copied here as that build left them.",
                L"before repair by " + StateBackups::WriterText(StateBackups::CurrentWriter()),
                summary,
                g_repairSnapshotInBackground.load());
            AppendStateLog(L"hooks.log", L"[migrate] " + (folder.empty() ? (L"the state snapshot before the repair FAILED: " + summary) : (L"state files copied into " + folder + L" before the repair (" + summary + L")")) + L"\n");
        }

        // Repair one state document (see RepairStateFilesWrittenByOlderBuilds).
        //   profileDir - the profile folder.
        //   target     - the document.
        //   returns    - the number of members restored and written.
        // Throws std::bad_alloc only (a file that cannot be read, parsed or written is left as it is).
        size_t RepairOneStateFile(const std::wstring& profileDir, const RepairTarget& target)
        {
            const std::wstring shadowPath = StateBackups::ShadowPathFor(profileDir, target.path);
            if (shadowPath.empty())
            {
                return 0;
            }
            uint64_t shadowSize = 0, mainSize = 0;
            int64_t shadowTime = 0, mainTime = 0;
            bool shadowExists = false, mainExists = false;
            DWORD statError = 0;
            if (!StatStateFile(shadowPath, shadowSize, shadowTime, shadowExists, statError) || !shadowExists)
            {
                return 0; // no shadow: no build that keeps unknown fields wrote this file yet
            }
            if (!StatStateFile(target.path, mainSize, mainTime, mainExists, statError) || !mainExists)
            {
                return 0; // no file: a deleted state file is not the repair's to bring back
            }
            if (mainTime <= shadowTime)
            {
                // Not written since the shadow: either untouched, or put back by hand from a backup (a copy keeps the old
                // time) — the user's restore stands.
                return 0;
            }
            if (StateCompat::TextStartsWithWriterStamp(ReadStateFileHead(target.path, 256)))
            {
                return 0; // written by a build that keeps unknown fields (the common case: one small read, not the whole file)
            }
            const StateFileRead mainRead = ReadStateFileUtf8(target.path);
            if (mainRead.status != StateFileStatus::Read || StateCompat::TextStartsWithWriterStamp(mainRead.text))
            {
                return 0; // unreadable (the guard has it), or written by a build that keeps unknown fields
            }
            auto main = json::Parse(mainRead.text);
            if (!main || main->type != json::Value::Type::Obj || StateCompat::HasWriterStamp(*main))
            {
                return 0;
            }
            const StateFileRead shadowRead = ReadStateFileUtf8(shadowPath);
            if (shadowRead.status != StateFileStatus::Read)
            {
                return 0;
            }
            const auto shadow = json::Parse(shadowRead.text);
            if (!shadow || !StateCompat::HasWriterStamp(*shadow))
            {
                return 0; // a shadow we did not write as one
            }
            const json::Value templ = target.roundTrip(json::Value::MkObj());
            std::vector<std::wstring> restoredPaths;
            const size_t restored = StateCompat::RestoreKeysDroppedByOlderWriter(*main, *shadow, templ, target.neverRestore, restoredPaths);
            if (restored == 0)
            {
                return 0; // nothing it dropped that we can prove; its first save in this run stamps it
            }
            EnsureRepairSnapshot(profileDir);
            if (!WriteStateDocumentIn(profileDir, target.path, std::move(*main), target.roundTrip, target.keepDropped))
            {
                AppendStateLog(L"hooks.log", L"[migrate] " + target.rel + L": an older Agentmaster dropped " + std::to_wstring(restored) +
                                                 L" member(s) this build can put back, but the repaired file could not be written (see the line above); it stays as it is\n");
                ForgetStateDocument(target.path);
                return 0;
            }
            // What was written is the repaired document, not this build's own serialization: judge the file again at its next
            // save instead of trusting the residue the write carried (StateCompat.h ApplyResidue).
            ForgetStateDocument(target.path);
            // One entry per path, with its count: a member restored on every session would otherwise fill the line.
            std::map<std::wstring, size_t> counts;
            for (const auto& p : restoredPaths)
            {
                ++counts[p];
            }
            std::wstring list;
            size_t shown = 0;
            for (const auto& [p, n] : counts)
            {
                if (shown++ == 12)
                {
                    list += L", …";
                    break;
                }
                list += (list.empty() ? L"" : L", ") + p + (n > 1 ? (L" \x00D7" + std::to_wstring(n)) : std::wstring{});
            }
            AppendStateLog(L"hooks.log", L"[migrate] " + target.rel + L": an older Agentmaster saved it without " + std::to_wstring(restored) +
                                             L" member(s) it does not know; put back from " + shadowPath + L" (" + list + L")\n");
            return restored;
        }
    }

    size_t RepairStateFilesWrittenByOlderBuilds(const std::wstring& profileDir) noexcept
    {
        size_t total = 0;
        try
        {
            if (profileDir.empty())
            {
                return 0;
            }
            // Volatile members of sessions.json (StateCompat.h RestoreKeysDroppedByOlderWriter): the unsent draft (a stale
            // one would be typed back into the box), the question guard, the "Fork interrupted" stop, the never-messaged
            // fork's source — each cleared by the app once it acted, so "absent on every record" cannot prove ignorance.
            // AI_TITLES.md: the AI-title mark too — the titler clears it once it acted (the session named, or renamed by the user),
            // and a mark brought back from the shadow after an older build ran could rename a tab the user has named since.
            static const std::set<std::wstring, std::less<>> kSessionsVolatile = {
                L"sessions[].pendingInput",       L"sessions[].pendingInputUnixMs", L"sessions[].pendingPasteRefs",
                L"sessions[].lastMessageWasQuestion", L"sessions[].stopForkedTurn", L"sessions[].forkParentId",
                L"sessions[].aiTitlePendingFrom",
                // PERSISTENCE.md §14: a one-shot mark the app spends when the session's claude starts — never brought back from
                // the shadow, or a session that started since would be started again at the next app start.
                L"sessions[].busyAtAppRestart",
                // DELIVERY.md §22: why the engine paused a runner, forgotten at every mode decision. Brought back after an older
                // build ran, the error hold would switch a runner on that the user has paused there.
                L"sessions[].autorunner.stopOnErrorPausedMode", L"sessions[].autorunner.stopOnErrorPausedEpisodeMs",
                L"sessions[].autorunner.undeliveredPausedMode", L"sessions[].autorunner.undeliveredPausedPromptId",
            };
            std::vector<RepairTarget> targets = {
                { profileDir + L"\\sessions.json", L"sessions.json", &SessionsRoundTrip, true, &kSessionsVolatile },
                { profileDir + L"\\settings.json", L"settings.json", &AppSettingsRoundTrip, true, nullptr },
                { profileDir + L"\\layout.json", L"layout.json", &LayoutRoundTrip, true, nullptr },
                { profileDir + L"\\open-windows.json", L"open-windows.json", &OpenWindowsRoundTrip, true, nullptr },
                { profileDir + L"\\templates.json", L"templates.json", &TemplatesRoundTrip, true, nullptr },
                { profileDir + L"\\recent-dirs.json", L"recent-dirs.json", &RecentDirsRoundTrip, true, nullptr },
                // keepDropped false: the history's loader drops entries ON PURPOSE (the cap, a duplicate), like launch-presets.
                { profileDir + L"\\filter-folders.json", L"filter-folders.json", &FilterFoldersRoundTrip, false, nullptr },
                { profileDir + L"\\model-list.json", L"model-list.json", &ModelListRoundTrip, true, nullptr },
                { profileDir + L"\\dir-colors.json", L"dir-colors.json", &DirColorsRoundTrip, true, nullptr },
                { profileDir + L"\\dir-env.json", L"dir-env.json", &DirEnvRoundTrip, true, nullptr },
                { profileDir + L"\\launch-presets.json", L"launch-presets.json", &LaunchPresetsRoundTrip, false, nullptr },
                // keepDropped false, as filter-folders.json: the trail's loader drops stops on purpose (the cap, a merged
                // neighbor, a gone shell). TAB_TRAIL.md.
                { profileDir + L"\\tab-trail.json", L"tab-trail.json", &TabTrailRoundTrip, false, nullptr },
            };
            // Every window record (the windows the older build saved; a record it deleted stays deleted).
            WIN32_FIND_DATAW fd{};
            const HANDLE find = ::FindFirstFileExW((profileDir + L"\\windows\\*.json").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
            if (find != INVALID_HANDLE_VALUE)
            {
                do
                {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    {
                        targets.push_back({ profileDir + L"\\windows\\" + fd.cFileName, std::wstring{ L"windows\\" } + fd.cFileName, &WindowRecordRoundTrip, true, nullptr });
                    }
                } while (::FindNextFileW(find, &fd));
                ::FindClose(find);
            }
            for (const auto& target : targets)
            {
                try
                {
                    total += RepairOneStateFile(profileDir, target);
                }
                catch (...)
                {
                    // Rule #18. Recovery: this file stays as the older build left it; the others are still looked at.
                    Agentmaster::LogSwallowedException(L"RepairStateFilesWrittenByOlderBuilds (one file)");
                }
            }
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"RepairStateFilesWrittenByOlderBuilds"); // Rule #18. Recovery: the files stay as they are
        }
        return total;
    }

    size_t RepairStateFileWrittenByOlderBuild(const std::wstring& profileDir, const std::wstring& path, const std::wstring& rel, StateRoundTrip roundTrip, bool keepDropped,
                                             const std::set<std::wstring, std::less<>>* neverRestore) noexcept
    {
        try
        {
            if (profileDir.empty() || path.empty() || !roundTrip)
            {
                return 0;
            }
            return RepairOneStateFile(profileDir, RepairTarget{ path, rel, roundTrip, keepDropped, neverRestore });
        }
        catch (...)
        {
            Agentmaster::LogSwallowedException(L"RepairStateFileWrittenByOlderBuild"); // Rule #18. Recovery: the file stays as it is
            return 0;
        }
    }

    // ---- disk ----

    void SaveSessions(const std::vector<SessionInfo>& sessions)
    {
        SaveSessionsIn(AgentmasterStateDir(), sessions);
    }

    void SaveSessionsIn(const std::wstring& profileDir, const std::vector<SessionInfo>& sessions)
    {
        const std::wstring path = profileDir + L"\\sessions.json";
        // Agentmaster (PERSISTENCE.md §17): the save goes through the compatibility layer like every state document — the
        // members a newer build wrote are kept, and the text carries this build's writer stamp — but by hand rather than
        // through WriteStateDocument, because the dedup below must compare the text that would actually be written. One
        // save of the file at a time (the same lock WriteStateDocument takes).
        const auto writeLock = StateDocWriteLock(StateGuardKey(path));
        std::lock_guard serialize{ *writeLock };
        auto prepared = PrepareStateDocument(path, SessionsDocument(sessions), &SessionsRoundTrip);
        if (!prepared)
        {
            return; // a newer build's format: not written (logged once by the format guard)
        }
        const std::wstring& content = prepared->text;
        // Agentmaster: skip the write when the serialized fleet is byte-identical to the last SUCCESSFUL
        // save. The registry autosave observer (Engine.cpp) fires on EVERY _notify — including notifies
        // that changed only a TRANSIENT, non-persisted field (a pending-input draft appear/clear, a
        // per-hook UI reaction, an enrichment refresh), which serialize to the SAME json. Without this,
        // each was a redundant full WriteAllUtf8 = a temp-file write + a forced FlushFileBuffers platter
        // flush + an atomic rename (measured hundreds of thousands of times in a long-lived instance —
        // real SSD wear + IO). A no-op write can never advance durability, so skipping an identical one
        // is always safe (Rule #16: the on-disk file already holds exactly this content). `s_last` is
        // updated only after a SUCCESSFUL write, so a failed save ([persist-fail]) is retried next notify
        // rather than silently latched off. Thread-safe: SaveSessions fires from several engine threads.
        // (The compared text includes the kept residue and the stamp, both stable while nobody else writes
        // the file, so an unchanged fleet still compares equal.) The dedup also compares the PATH: a save
        // into another profile folder (the harness's scratch profiles) is never skipped for matching text.
        static std::mutex s_lastMtx;
        static std::wstring s_last;
        static std::wstring s_lastPath;
        {
            std::lock_guard lk{ s_lastMtx };
            if (path == s_lastPath && content == s_last)
            {
                return; // nothing PERSISTED changed since the last save -> no forced disk write
            }
        }
        if (WriteAllUtf8(path, content))
        {
            NoteStateDocumentWritten(path, *prepared);
            std::lock_guard lk{ s_lastMtx };
            s_last = content;
            s_lastPath = path;
        }
    }
    std::vector<SessionInfo> LoadSessions()
    {
        // SESSIONS_STORE.md: the store when the profile has one (read-only: another process reads while the app writes),
        // else sessions.json as before.
        return LoadFleetReadOnlyIn(AgentmasterStateDir());
    }

    FleetLoad LoadSessionsForStartup()
    {
        return LoadSessionsForStartupIn(AgentmasterStateDir());
    }

    FleetLoad LoadSessionsForStartupIn(const std::wstring& profileDir)
    {
        // SESSIONS_STORE.md: the fleet store's startup open (the migration of sessions.json included).
        return OpenFleetForStartupIn(profileDir);
    }

    FleetLoad ReadSessionsJsonForStartupIn(const std::wstring& profileDir)
    {
        FleetLoad out;
        const std::wstring path = profileDir + L"\\sessions.json";
        // The longer budget: the whole workspace depends on this one read, so a lock gets seconds, not milliseconds.
        const StateFileRead read = ReadStateFileUtf8(path, kStartupStateReadRetryBudgetMs);
        out.fileStatus = read.status;
        if (read.status == StateFileStatus::Missing)
        {
            out.usable = true; // a fresh profile, or one that never saved a session: nothing to lose
            return out;
        }
        if (read.status == StateFileStatus::Unreadable)
        {
            out.problem = L"the file could not be opened or read (Windows error " + DescribeStateFileError(read.error) + L")";
            MarkStateFileKeepBeforeReplace(path);
            return out;
        }
        // Parsed ONCE (a long-lived fleet is ~10 MB) and walked like DeserializeSessions does.
        const auto parsed = json::Parse(read.text);
        const json::Value* arr = (parsed && parsed->type == json::Value::Type::Obj) ? parsed->Find(L"sessions") : nullptr;
        if (!arr || arr->type != json::Value::Type::Arr)
        {
            out.problem = IsBlankStateText(read.text) ? L"the file is empty" :
                          !parsed                     ? L"its content is not valid JSON (a torn or damaged write)" :
                                                        L"it holds no \"sessions\" list";
            MarkStateFileKeepBeforeReplace(path);
            return out;
        }
        out.sessions.reserve(arr->arr.size());
        for (const auto& sv : arr->arr)
        {
            out.sessions.push_back(SessionFromJson(sv));
        }
        out.usable = true;
        MarkStateFileSafeToReplace(path); // loaded: the first save needs no second read of the file
        return out;
    }

    std::wstring PreserveWorkspaceForRecovery(std::wstring_view reason) noexcept
    {
        try
        {
            return PreserveWorkspaceForRecoveryIn(AgentmasterStateDir(), reason);
        }
        catch (...)
        {
            // Rule #18: the profile path itself could not be built (std::bad_alloc). Recovery: no snapshot.
            Agentmaster::LogSwallowedException(L"PreserveWorkspaceForRecovery");
            return {};
        }
    }

    std::wstring PreserveWorkspaceForRecoveryIn(const std::wstring& profileDir, std::wstring_view reason) noexcept
    {
        std::wstring dir;
        try
        {
            const std::wstring& profile = profileDir;
            const std::wstring root = profile + L"\\recovery";
            ::CreateDirectoryW(root.c_str(), nullptr); // may exist from an earlier episode
            const std::wstring stamp = LocalStampForStateCopy();
            DWORD mkdirError = 0;
            for (int n = 1; n <= 99 && dir.empty(); ++n)
            {
                const std::wstring candidate = root + L"\\" + stamp + (n > 1 ? (L"-" + std::to_wstring(n)) : std::wstring{});
                if (::CreateDirectoryW(candidate.c_str(), nullptr))
                {
                    dir = candidate;
                }
                else if ((mkdirError = ::GetLastError()) != ERROR_ALREADY_EXISTS)
                {
                    break; // no permission / disk full: no folder to keep anything in
                }
            }
            if (dir.empty())
            {
                AppendStateLog(L"hooks.log", L"[persist-guard] sessions.json could not be used at startup (" + std::wstring{ reason } +
                                                 L"), and no recovery folder could be created under " + root + L" (error " + DescribeStateFileError(mkdirError) +
                                                 L"): the workspace files were NOT copied\n");
                return {};
            }

            // Copy one file; a missing source is simply not part of this workspace.
            std::wstring copied, failed;
            size_t copiedCount = 0;
            const auto copyOne = [&](const std::wstring& from, const std::wstring& to, const std::wstring& label) {
                if (::CopyFileW(from.c_str(), to.c_str(), TRUE))
                {
                    ++copiedCount;
                    copied += (copied.empty() ? L"" : L", ") + label;
                    return true;
                }
                const DWORD e = ::GetLastError();
                if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND)
                {
                    failed += (failed.empty() ? L"" : L", ") + label + L" (error " + DescribeStateFileError(e) + L")";
                }
                return false;
            };
            const std::wstring sessionsPath = profile + L"\\sessions.json";
            const bool sessionsKept = copyOne(sessionsPath, dir + L"\\sessions.json", L"sessions.json");
            // SESSIONS_STORE.md: the fleet store and its WAL, copied as a PAIR (the WAL holds commits the file does not have
            // yet). The store could not be used when this runs, so no connection holds it and the copy is consistent.
            for (const wchar_t* leaf : { L"sessions.db", L"sessions.db-wal" })
            {
                copyOne(profile + L"\\" + leaf, dir + L"\\" + leaf, leaf);
            }
            for (const wchar_t* leaf : { L"open-windows.json", L"settings.json", L"layout.json" })
            {
                copyOne(profile + L"\\" + leaf, dir + L"\\" + leaf, leaf);
            }
            // Every window record: the restore that follows re-homes none of their Claude tabs, and a window left with
            // only its Manager page deletes its record — these copies are the window-to-tabs map.
            const std::wstring windowsDir = profile + L"\\windows";
            WIN32_FIND_DATAW fd{};
            const HANDLE find = ::FindFirstFileW((windowsDir + L"\\*.json").c_str(), &fd);
            if (find != INVALID_HANDLE_VALUE)
            {
                ::CreateDirectoryW((dir + L"\\windows").c_str(), nullptr);
                do
                {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    {
                        copyOne(windowsDir + L"\\" + fd.cFileName, dir + L"\\windows\\" + fd.cFileName, std::wstring{ L"windows\\" } + fd.cFileName);
                    }
                } while (::FindNextFileW(find, &fd));
                ::FindClose(find);
            }

            // The note a user (or support) finds in the folder. Written directly, not through WriteAllUtf8: it is not a
            // JSON state file, and it is created once.
            const std::wstring readme =
                L"Agentmaster could not use its list of saved sessions (sessions.db, or sessions.json before it) when it started, at " + stamp +
                L":\r\n" + std::wstring{ reason } + L".\r\n\r\n" +
                L"It started without them, so its windows came back without their Claude tabs, and its next saves replace\r\n"
                L"these files. The files in this folder are copies of the workspace as it was BEFORE that start changed\r\n"
                L"anything: sessions.db + sessions.db-wal or sessions.json (the saved sessions; a sessions.db is never written\r\n"
                L"over while it cannot be used), windows\\ (each window's tabs), open-windows.json (the windows\r\n"
                L"that were open), settings.json and layout.json (Agentmaster's settings).\r\n\r\n"
                L"To bring the workspace back: close Agentmaster, copy these files back into\r\n" +
                profile + L"\r\n(replace the files there when asked), and start Agentmaster again.\r\n\r\n" +
                L"Copied: " + (copied.empty() ? std::wstring{ L"nothing" } : copied) + L"\r\n" +
                (failed.empty() ? std::wstring{} : (L"Could not be copied: " + failed + L"\r\n"));
            const std::string readmeBytes = Utf16ToUtf8(readme);
            const HANDLE h = ::CreateFileW((dir + L"\\README.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                DWORD wrote = 0;
                ::WriteFile(h, readmeBytes.data(), static_cast<DWORD>(readmeBytes.size()), &wrote, nullptr);
                ::CloseHandle(h);
            }

            // The copy holds sessions.json's bytes now, so the guard need not keep a second one; when it could not be
            // copied (a lock), its keep-before-replace mark stays and the first save keeps whatever it then holds.
            if (sessionsKept)
            {
                MarkStateFileSafeToReplace(sessionsPath);
            }
            AppendStateLog(L"hooks.log", L"[persist-guard] sessions.json could not be used at startup (" + std::wstring{ reason } +
                                             L"): Agentmaster starts without its saved sessions; the workspace as it was is kept in " + dir + L" (" +
                                             std::to_wstring(copiedCount) + L" file(s): " + (copied.empty() ? std::wstring{ L"none" } : copied) + L")" +
                                             (failed.empty() ? std::wstring{} : (L"; NOT copied: " + failed)) + L"\n");
        }
        catch (...)
        {
            // Rule #18. Recovery: whatever was copied stays; the caller starts as it would have without the snapshot.
            Agentmaster::LogSwallowedException(L"PreserveWorkspaceForRecoveryIn");
        }
        return dir;
    }
    void SaveTemplates(const std::vector<PlanTemplate>& templates)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\templates.json", TemplatesDocument(templates), &TemplatesRoundTrip);
    }
    std::vector<PlanTemplate> LoadTemplates()
    {
        return DeserializeTemplates(ReadAllUtf8(AgentmasterStateDir() + L"\\templates.json"));
    }
    void SaveRecentDirs(const std::vector<std::wstring>& dirs)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\recent-dirs.json", RecentDirsDocument(dirs), &RecentDirsRoundTrip);
    }
    std::vector<std::wstring> LoadRecentDirs()
    {
        return DeserializeRecentDirs(ReadAllUtf8(AgentmasterStateDir() + L"\\recent-dirs.json"));
    }

    std::vector<SidePanelFolderFilter> LoadFilterFolderHistoryIn(const std::wstring& profileDir)
    {
        return DeserializeFilterFolderHistory(ReadAllUtf8(profileDir + L"\\filter-folders.json"));
    }
    std::vector<SidePanelFolderFilter> LoadFilterFolderHistory()
    {
        return LoadFilterFolderHistoryIn(AgentmasterStateDir());
    }
    std::vector<SidePanelFolderFilter> RememberFilterFolderPicksIn(const std::wstring& profileDir, const std::vector<SidePanelFolderFilter>& picks, bool onlyMissing)
    {
        // One read-modify-write at a time in this process: every window's UI thread writes this one list, and two picks
        // racing between one window's read and its write would lose the other's. Function-local, so it is built on first
        // use (C++11 thread-safe) and never held across anything but this file's own read and write.
        static std::mutex s_rmw;
        const std::lock_guard<std::mutex> hold{ s_rmw };
        const std::wstring path = profileDir + L"\\filter-folders.json";
        // The FRESHEST file, never an in-memory copy: another window may have picked a folder a moment ago.
        // PERSISTENCE.md §15: a history that exists but cannot be read is not an empty one — pushing onto nothing and saving
        // would replace every remembered pick with these. Write nothing then (the read logged it and marked the file).
        const StateFileRead current = ReadStateFileUtf8(path);
        if (current.status == StateFileStatus::Unreadable)
        {
            return {};
        }
        const std::vector<SidePanelFolderFilter> before = DeserializeFilterFolderHistory(current.text);
        std::vector<SidePanelFolderFilter> after = SidePanelFolderHistoryAfterPicks(before, picks, onlyMissing);
        if (after == before)
        {
            return after; // nothing moved (a repick of the top folder, a seeding that found everything): no write
        }
        // keepDropped false: the loader drops entries on purpose (the cap, a duplicate), so a dropped one must stay dropped
        // instead of riding along as residue at every save (PERSISTENCE.md §17, as launch-presets.json).
        WriteStateDocumentIn(profileDir, path, FilterFoldersDocument(after), &FilterFoldersRoundTrip, /*keepDroppedElements*/ false);
        return after;
    }
    std::vector<SidePanelFolderFilter> RememberFilterFolderPicks(const std::vector<SidePanelFolderFilter>& picks, bool onlyMissing)
    {
        return RememberFilterFolderPicksIn(AgentmasterStateDir(), picks, onlyMissing);
    }

    TabTrail LoadTabTrailIn(const std::wstring& profileDir)
    {
        // ReadStateFileUtf8, not ReadAllUtf8: an Unreadable read marks the file, so the trail's next save copies it aside before
        // replacing it (PERSISTENCE.md §15) — the in-memory trail that save writes started empty BECAUSE the file could not
        // be read, and it must not silently take the old one's place.
        const StateFileRead read = ReadStateFileUtf8(profileDir + L"\\tab-trail.json");
        if (read.status != StateFileStatus::Read)
        {
            return {};
        }
        const auto parsed = json::Parse(read.text);
        if (!parsed)
        {
            return {}; // text that does not parse: no trail (the writer's guard copies such a file aside at the next save)
        }
        return TabTrailFromDocument(*parsed);
    }
    TabTrail LoadTabTrail()
    {
        return LoadTabTrailIn(AgentmasterStateDir());
    }
    bool SaveTabTrailIn(const std::wstring& profileDir, json::Value document)
    {
        // keepDropped false: the loader drops stops on purpose (see the declaration), so a dropped stop stays dropped.
        return WriteStateDocumentIn(profileDir, profileDir + L"\\tab-trail.json", std::move(document), &TabTrailRoundTrip, /*keepDroppedElements*/ false);
    }
    bool SaveTabTrail(json::Value document)
    {
        return SaveTabTrailIn(AgentmasterStateDir(), std::move(document));
    }

    void SaveModelList(const std::vector<std::wstring>& models)
    {
        // Carry the remembered model across the rewrite: this call replaces the LIST only, and the
        // freshest file is the only place the "last" key lives.
        const std::wstring path = ModelListPath();
        // Agentmaster (PERSISTENCE.md §15/§17): a read-modify-write of a file that could not be read would carry "no
        // remembered model" over the real one — write nothing then (the read logged it; the guard would refuse anyway).
        const StateFileRead current = ReadStateFileUtf8(path);
        if (current.status == StateFileStatus::Unreadable)
        {
            return;
        }
        WriteStateDocument(path, ModelListDocument(models, DeserializeLastSpecifiedModel(current.text)), &ModelListRoundTrip);
    }
    std::vector<std::wstring> LoadModelList()
    {
        return DeserializeModelList(ReadAllUtf8(ModelListPath()));
    }
    std::wstring LoadLastSpecifiedModel()
    {
        return DeserializeLastSpecifiedModel(ReadAllUtf8(ModelListPath()));
    }
    void RememberSpecifiedModel(std::wstring_view id)
    {
        // A blank id is "Default", not a model: it must neither reach the list nor clear the
        // remembered model, so stop before touching the file at all.
        const std::wstring trimmed = TrimModelId(id);
        if (trimmed.empty())
        {
            return;
        }
        // Re-read the FRESHEST file rather than trusting an in-memory copy: any window can add a
        // model at any time, and this list is small enough that the read is free. The list entry and
        // the "last" key are written together, so they always name the same id in the same spelling.
        const std::wstring path = ModelListPath();
        // Agentmaster (PERSISTENCE.md §15/§17): an unreadable list is not "an empty list" — pushing onto nothing and saving
        // would replace every model the user added with this one. Write nothing then (the read logged it).
        const StateFileRead current = ReadStateFileUtf8(path);
        if (current.status == StateFileStatus::Unreadable)
        {
            return;
        }
        WriteStateDocument(path, ModelListDocument(PushModelListEntry(DeserializeModelList(current.text), trimmed), trimmed), &ModelListRoundTrip);
    }
    void ResetModelList(const std::vector<std::wstring>& ids)
    {
        // Replace, don't merge — this IS the reset. Built by re-pushing in REVERSE so the shared
        // dedupe/trim/cap rules apply exactly once and the given order survives (push puts each at
        // the front, so walking backwards reproduces the input order).
        std::vector<std::wstring> out;
        for (auto it = ids.rbegin(); it != ids.rend(); ++it)
        {
            out = PushModelListEntry(std::move(out), *it);
        }
        // SaveModelList, not a raw write: it keeps the "last" key, because a fetch is not a model the
        // user chose and the next prompt must still open with the one they last committed.
        SaveModelList(out);
    }
    std::wstring LaunchPresetsPath()
    {
        return AgentmasterStateDir() + L"\\launch-presets.json";
    }
    std::wstring LoadLaunchPresetsText()
    {
        return ReadAllUtf8(LaunchPresetsPath());
    }
    bool SaveLaunchPresetsText(std::wstring_view text)
    {
        // WriteAllUtf8 is the atomic temp+rename writer every profile file uses; it logs a failed
        // write as [persist-fail] itself, so a refused write is visible without a second log here.
        // Agentmaster (PERSISTENCE.md §17): the text (LaunchPresetsConfigToJson's, the one caller) goes through the
        // compatibility layer as its document — a newer build's members are kept, and the elements this build's loader
        // drops on purpose (0.6.8.18's untouched template presets) stay dropped (keepDropped false). Text that is not a
        // JSON document cannot carry a residue: it is written as given, through the same guarded writer.
        auto doc = json::Parse(text);
        if (!doc || doc->type != json::Value::Type::Obj)
        {
            return WriteAllUtf8(LaunchPresetsPath(), text);
        }
        return WriteStateDocument(LaunchPresetsPath(), std::move(*doc), &LaunchPresetsRoundTrip, false);
    }

    json::Value LaunchPresetsRoundTrip(const json::Value& disk)
    {
        return LaunchPresetsConfigToDocument(LaunchPresetsConfigFromDocument(disk));
    }
    void SaveOpenWindows(const std::vector<std::wstring>& windowIds)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\open-windows.json", OpenWindowsDocument(windowIds), &OpenWindowsRoundTrip);
    }
    std::vector<std::wstring> LoadOpenWindows()
    {
        return DeserializeOpenWindows(ReadAllUtf8(AgentmasterStateDir() + L"\\open-windows.json"));
    }

    // ===== Tab naming + per-directory color (Agentmaster) =====

    namespace
    {
        std::wstring LowerCopy(std::wstring s)
        {
            for (auto& c : s)
            {
                c = static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c)));
            }
            return s;
        }

        // Strip trailing path separators ('/' or '\\') but keep a bare root ("C:\\" / "/").
        std::wstring StripTrailingSep(std::wstring s)
        {
            while (s.size() > 1 && (s.back() == L'\\' || s.back() == L'/'))
            {
                if (s.size() == 3 && s[1] == L':')
                {
                    break; // "C:\" — keep the root separator
                }
                s.pop_back();
            }
            return s;
        }

        // dir-colors.json is read-modify-written; one process (M9) but many window threads.
        std::mutex g_dirColorMtx;
        // dir-env.json (the per-directory env overrides) is read-modify-written the same way.
        std::mutex g_dirEnvMtx;

        // --- Auto tab-color allocator (Agentmaster) -------------------------------------------------
        // A fixed palette of distinct, readable tab colors. A directory with no explicit (user-picked)
        // color is dealt one of these AUTO and the choice is **persisted to dir-colors.json**, so a
        // directory keeps the SAME color permanently — across its tabs, all windows, and restarts (the
        // user "gets used to" a folder's color). dir-colors.json is therefore the single source of
        // truth: the set of palette colors already assigned to some folder IS the "color collection".
        // A new dir is dealt the first color in its seeded probe order that no other folder already
        // holds; when every palette color is taken ("the color list is over") the collection resets —
        // colors may be reused, but the deal still avoids any color a tab is ACTIVELY showing in any
        // window. A user color pick overrides + persists the same way (and fans out to the dir's tabs).
        // g_dirColorMtx guards this state.
        const wchar_t* const kAutoPalette[] = {
            L"#E06C75", L"#E5C07B", L"#98C379", L"#56B6C2", L"#61AFEF", L"#C678DD",
            L"#D19A66", L"#BE5046", L"#528BFF", L"#7FD962", L"#FF9E64", L"#2BBAC5",
            L"#B267E6", L"#F78C6C",
        };
        constexpr size_t kAutoPaletteCount = sizeof(kAutoPalette) / sizeof(kAutoPalette[0]);

        // The seed only randomizes the probe ORDER for a dir's FIRST-ever assignment (which then
        // persists permanently); it never moves an already-assigned color. Engine init installs a
        // random one; a test/headless caller gets a lazy random one (or a fixed one via SeedDirColors).
        uint64_t g_colorSeed{ 0 };
        bool g_colorSeedSet{ false };

        // Install a fresh random seed if one was never set. The Engine seeds at init; this is the
        // fallback for headless/test callers that touch a color before the engine runs. Caller holds
        // g_dirColorMtx.
        void EnsureColorSeedLocked()
        {
            if (!g_colorSeedSet)
            {
                std::random_device rd;
                g_colorSeed = (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd());
                g_colorSeedSet = true;
            }
        }

        // splitmix64 — a tiny, well-distributed PRNG step used to shuffle the probe order.
        uint64_t Splitmix64(uint64_t& s)
        {
            uint64_t z = (s += 0x9E3779B97F4A7C15ull);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            return z ^ (z >> 31);
        }

        // The "fixed but randomized sequence": a deterministic permutation of palette indices for a
        // directory key, keyed by (seed, key). The first element is the dir's preferred color;
        // collision-avoidance walks the rest. Pure (the seed is passed in) so it is unit-testable.
        std::vector<size_t> ColorProbeOrder(const std::wstring& key, uint64_t seed)
        {
            uint64_t h = 1469598103934665603ull ^ seed; // FNV-1a basis, seeded
            for (const wchar_t c : key)
            {
                h ^= static_cast<uint64_t>(static_cast<uint16_t>(c));
                h *= 1099511628211ull;
            }
            std::vector<size_t> order(kAutoPaletteCount);
            for (size_t i = 0; i < kAutoPaletteCount; ++i)
            {
                order[i] = i;
            }
            uint64_t st = h ? h : 0x123456789abcdefull; // avoid an all-zero PRNG state
            for (size_t i = kAutoPaletteCount; i > 1; --i) // Fisher-Yates over the indices
            {
                const size_t j = static_cast<size_t>(Splitmix64(st) % i);
                std::swap(order[i - 1], order[j]);
            }
            return order;
        }

        // Case-insensitive "#RRGGBB" membership in the auto palette. The sound signal that a persisted
        // entry was AUTO-assigned (the auto path can only ever emit a palette color) vs an explicit
        // user pick (an off-palette hex) — used by ChooseDirColor (a user pick never blocks a palette
        // slot) and the one-time v1->v2 de-collide migration.
        bool IsAutoPaletteColor(const std::wstring& hex)
        {
            const std::wstring low = LowerCopy(hex);
            for (const auto* p : kAutoPalette)
            {
                if (low == LowerCopy(p))
                {
                    return true;
                }
            }
            return false;
        }
    }

    bool IsGenericDirName(const std::wstring& segment)
    {
        // Top-20 generic build/output/dependency/structural folder names (compared case-folded).
        static const std::unordered_set<std::wstring> kGeneric = {
            L"bin", L"obj", L"debug", L"release", L"build", L"out", L"dist", L"target",
            L"publish", L"bld", L"x64", L"x86", L"win32", L"arm64", L"node_modules",
            L"packages", L"src", L"lib", L"temp", L"tmp",
        };
        return kGeneric.find(LowerCopy(segment)) != kGeneric.end();
    }

    namespace
    {
        // Title-word separators for the naming techniques: the characters users separate folder-name
        // "words" with ('.', '-', '_', whitespace). Deliberately a fixed set — NOT iswalnum's
        // complement — so decorated names like "C++Project" or "App (copy)" don't shatter into
        // surprising fragments.
        bool IsTitleWordSep(wchar_t c)
        {
            return c == L'.' || c == L'-' || c == L'_' || std::iswspace(static_cast<wint_t>(c)) != 0;
        }

        // TabTitleNaming::LastWord — the last separator-delimited word of the folder name
        // ("Potato.Tomato.SlangGang" -> "SlangGang"); a name with no separators (or nothing but
        // separators) stays whole ("PotatoTomato").
        std::wstring TitleLastWord(const std::wstring& name)
        {
            size_t end = name.size();
            while (end > 0 && IsTitleWordSep(name[end - 1]))
            {
                --end; // trailing separators never make an empty last word ("Potato.Tomato." -> "Tomato")
            }
            if (end == 0)
            {
                return name; // nothing but separators -> whole (never empty)
            }
            size_t begin = end;
            while (begin > 0 && !IsTitleWordSep(name[begin - 1]))
            {
                --begin;
            }
            return name.substr(begin, end - begin);
        }

        // TabTitleNaming::Capitals — the capital letters only ("PotaTo.Tomato.Slang" -> "PTTS").
        // A name with NO capitals falls back to its word initials uppercased ("potato tomato" ->
        // "PT"); a single all-lowercase word stays as-is (a one-letter title helps nobody).
        std::wstring TitleCapitals(const std::wstring& name)
        {
            std::wstring caps;
            for (const wchar_t c : name)
            {
                if (std::iswupper(static_cast<wint_t>(c)))
                {
                    caps.push_back(c);
                }
            }
            if (!caps.empty())
            {
                return caps;
            }
            std::wstring initials;
            bool atWordStart = true;
            for (const wchar_t c : name)
            {
                if (IsTitleWordSep(c))
                {
                    atWordStart = true;
                    continue;
                }
                if (atWordStart)
                {
                    initials.push_back(static_cast<wchar_t>(std::towupper(static_cast<wint_t>(c))));
                    atWordStart = false;
                }
            }
            return initials.size() >= 2 ? initials : name;
        }
    }

    std::wstring DeriveSessionTitle(const std::wstring& workingDir, const TitleNamingOptions& opts)
    {
        std::wstring base;
        std::wstring parentLeaf; // the meaningful folder's own parent name ("" at/above a drive/share root)
        try
        {
            // Walk up from the leaf to the first non-generic segment (K:\proj\bin\Debug -> "proj").
            std::filesystem::path cur{ StripTrailingSep(workingDir) };
            while (!cur.empty())
            {
                const std::wstring leaf = cur.filename().wstring();
                if (!leaf.empty() && leaf != L"." && leaf != L".." && !IsGenericDirName(leaf))
                {
                    base = leaf;
                    break;
                }
                const auto parent = cur.parent_path();
                if (parent.empty() || parent == cur)
                {
                    break; // reached the root with nothing but generic segments
                }
                cur = parent;
            }
            if (base.empty())
            {
                // All-generic (or rootless) -> fall back to the actual leaf.
                cur = std::filesystem::path{ StripTrailingSep(workingDir) };
                base = cur.filename().wstring();
            }
            // The segment ABOVE the meaningful folder — the TwoFolders prefix. A drive/share root
            // decomposes to an empty filename ("C:\" -> ""), and "."/".." add nothing.
            const std::wstring up = cur.parent_path().filename().wstring();
            if (up != L"." && up != L"..")
            {
                parentLeaf = up;
            }
        }
        catch (...)
        {
            // Forensics: a std::filesystem throw on a pathological working dir silently drops the
            // session to the "claude" fallback title — a visible-but-unexplained naming regression.
            LogSwallowedException(L"DeriveSessionTitle (path decompose)");
        }
        if (base.empty())
        {
            base = L"claude"; // never empty
        }

        // The naming technique (the cog's "Tab title naming" dropdown).
        std::wstring title;
        switch (opts.naming)
        {
        case TabTitleNaming::FolderName:
            title = base;
            break;
        case TabTitleNaming::TwoFolders:
            title = parentLeaf.empty() ? base : parentLeaf + L"/" + base;
            break;
        case TabTitleNaming::Capitals:
            title = TitleCapitals(base);
            break;
        case TabTitleNaming::Branch:
            // No branch (not a git repo / unreadable HEAD) -> the folder name; never empty.
            title = !opts.branch.empty() ? opts.branch : base;
            break;
        case TabTitleNaming::BranchFolder:
            title = opts.branch.empty() ? base : opts.branch + L"/" + base;
            break;
        case TabTitleNaming::BranchTwoFolders:
        {
            // The branch prefixed onto the TwoFolders output; each absent component (no parent
            // folder below the drive root / no branch) simply drops with its separator.
            const std::wstring two = parentLeaf.empty() ? base : parentLeaf + L"/" + base;
            title = opts.branch.empty() ? two : opts.branch + L"/" + two;
            break;
        }
        case TabTitleNaming::LastWord:
        default:
            title = TitleLastWord(base);
            break;
        }

        // Path-separator normalization — UNCONDITIONAL, deliberately not a setting: any '\' in the
        // derived title reads as '/' (titles show path-ish fragments — branch + folder components —
        // and those always render forward-slashed).
        for (auto& c : title)
        {
            if (c == L'\\')
            {
                c = L'/';
            }
        }

        // Output transforms: the case pick, then any whitespace -> '_' (order irrelevant — neither
        // changes the other's input class).
        if (opts.caseMode == TabTitleCase::Lower || opts.caseMode == TabTitleCase::Upper)
        {
            for (auto& c : title)
            {
                c = (opts.caseMode == TabTitleCase::Lower) ?
                        static_cast<wchar_t>(std::towlower(static_cast<wint_t>(c))) :
                        static_cast<wchar_t>(std::towupper(static_cast<wint_t>(c)));
            }
        }
        if (opts.spacesToUnderscores)
        {
            for (auto& c : title)
            {
                if (std::iswspace(static_cast<wint_t>(c)))
                {
                    c = L'_';
                }
            }
        }

        // A SAFETY NET only, in every mode: a runaway title trims past 255 chars to 252 + "..."
        // (== 255 total). Deliberately generous — real folder/branch combos stay whole and the tab
        // strip's own visual trimming handles display width; this only bounds a degenerate input.
        if (title.size() > 255)
        {
            return title.substr(0, 252) + L"...";
        }
        return title;
    }

    std::wstring DeriveSessionTitle(const std::wstring& workingDir)
    {
        // The configured convenience every launch/adopt/fork seam calls: apply the cog's CURRENT
        // "Tab title naming" settings, read fresh from disk so a Save applies to the very next
        // launch in every window. (Tests + the cog preview use the pure 2-arg form.) The branch is
        // resolved only when the technique consumes it — the .git walk is cheap (a few small reads)
        // but not free, and non-branch modes shouldn't pay it per launch.
        auto opts = TitleNamingFromSettings(LoadAppSettings());
        if (TitleNamingUsesBranch(opts.naming))
        {
            opts.branch = ReadGitBranchForDir(workingDir);
        }
        return DeriveSessionTitle(workingDir, opts);
    }

    TitleNamingOptions TitleNamingFromSettings(const AppSettings& s)
    {
        TitleNamingOptions o;
        o.naming = s.tabTitleNaming;
        o.caseMode = s.tabTitleCase;
        o.spacesToUnderscores = s.tabTitleSpacesToUnderscores;
        return o;
    }

    std::wstring DeriveSuffixedTitle(const std::wstring& sourceTitle, std::wstring_view word)
    {
        // Only a trailing " (<word>)" or " (<word> N)" group counts — recognize it and BUMP the counter
        // rather than appending another suffix (the "X (fork) (fork)" growth). A nested/earlier paren
        // group ("Foo (bar)"), a non-matching trailer ("Foo (1.0)"), or ANOTHER word's group
        // ("Foo (fork)" under word "handover") is left intact and just gets " (<word>)". The
        // generalized DeriveForkTitle body verbatim, "fork" -> `word` (COMMANDS.md: the /handover
        // successor tab shares the derivation).
        const std::wstring w{ word };
        if (!sourceTitle.empty() && sourceTitle.back() == L')')
        {
            const auto open = sourceTitle.rfind(L'('); // the LAST '(' -> the trailing group, nested-paren safe
            if (open != std::wstring::npos && open > 0 && sourceTitle[open - 1] == L' ')
            {
                const std::wstring prefix = sourceTitle.substr(0, open - 1); // text before the " (" separator
                const std::wstring inner = sourceTitle.substr(open + 1, sourceTitle.size() - open - 2); // between ( and )
                if (inner == w)
                {
                    return prefix + L" (" + w + L" 2)"; // the unnumbered first -> the second
                }
                if (inner.rfind(w + L" ", 0) == 0)
                {
                    const std::wstring numStr = inner.substr(w.size() + 1);
                    bool allDigits = !numStr.empty();
                    for (const wchar_t c : numStr)
                    {
                        if (c < L'0' || c > L'9')
                        {
                            allDigits = false;
                            break;
                        }
                    }
                    if (allDigits)
                    {
                        unsigned long long n = 0;
                        for (const wchar_t c : numStr)
                        {
                            n = n * 10ull + static_cast<unsigned long long>(c - L'0');
                        }
                        return prefix + L" (" + w + L" " + std::to_wstring(n + 1) + L")";
                    }
                }
            }
        }
        return sourceTitle + L" (" + w + L")";
    }

    std::wstring DeriveForkTitle(const std::wstring& sourceTitle)
    {
        return DeriveSuffixedTitle(sourceTitle, L"fork");
    }

    std::wstring NormDirKey(const std::wstring& dir)
    {
        std::wstring s = dir;
#ifdef _WIN32
        for (auto& ch : s)
        {
            if (ch == L'/')
            {
                ch = L'\\';
            }
        }
        while (s.size() > 3 && s.back() == L'\\')
        {
            s.pop_back();
        }
        s = LowerCopy(s);
#else
        while (s.size() > 1 && s.back() == L'/')
        {
            s.pop_back();
        }
#endif
        return s;
    }

    void SeedDirColors(uint64_t seed)
    {
        std::lock_guard guard{ g_dirColorMtx };
        g_colorSeed = seed;
        g_colorSeedSet = true;
    }

    std::wstring AutoDirColorHex(const std::wstring& dir)
    {
        // PURE PREVIEW (no disk, no allocation): a representative color for a directory that has NO
        // persisted color yet — the first color of its seeded probe order. Callers that want the dir's
        // REAL (permanent) color check GetDirColor first (the Sessions-page chip does); this is only
        // the fallback for a never-assigned dir. The permanent, collision-free pick is AssignDirAutoColor.
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirColorMtx };
        EnsureColorSeedLocked();
        return kAutoPalette[ColorProbeOrder(key, g_colorSeed).front()];
    }

    std::wstring ChooseDirColor(const std::wstring& dirKey,
                                const std::vector<std::pair<std::wstring, std::wstring>>& existing,
                                const std::unordered_set<std::wstring>& activeColors,
                                uint64_t seed)
    {
        // PURE core of the permanent allocator (no disk; unit-testable). Given the existing folder ->
        // color map (dir-colors.json) and the colors currently shown by OPEN tabs, choose a color for
        // dirKey:
        //   0) already assigned -> return it (permanence: a folder never changes color on its own).
        //   1) the first palette color in the dir's probe order that NO folder already holds (keeps the
        //      folder<->color mapping unique while colors remain) — the normal case.
        //   2) "the color list is over" (every palette color already assigned to some folder): the
        //      collection RESETS — reuse is allowed, but still avoid any color an open tab is showing.
        //   3) every palette color is active (more open dirs than the 14 colors) — reuse is
        //      unavoidable; fall back to the dir's preferred color.
        for (const auto& [k, h] : existing)
        {
            if (k == dirKey)
            {
                return h;
            }
        }
        std::unordered_set<std::wstring> assigned; // palette colors already held by some folder
        for (const auto& [k, h] : existing)
        {
            if (IsAutoPaletteColor(h))
            {
                assigned.insert(h);
            }
        }
        const auto order = ColorProbeOrder(dirKey, seed);
        for (const size_t idx : order) // 1) a color no folder has yet
        {
            const std::wstring c = kAutoPalette[idx];
            if (assigned.find(c) == assigned.end())
            {
                return c;
            }
        }
        for (const size_t idx : order) // 2) palette exhausted -> reset; avoid actively-shown colors
        {
            const std::wstring c = kAutoPalette[idx];
            if (activeColors.find(c) == activeColors.end())
            {
                return c;
            }
        }
        return kAutoPalette[order.front()]; // 3) all colors active -> unavoidable reuse
    }

    std::wstring AssignDirAutoColor(const std::wstring& dir, const std::vector<std::wstring>& openDirKeys)
    {
        // Deal `dir` a PERMANENT auto color (ChooseDirColor) and persist it to dir-colors.json, so the
        // folder keeps that color across tabs / windows / restarts (Rule #12). Called only for a dir
        // with no persisted color yet (the caller checks GetDirColor first). User picks do NOT come
        // here — they flow through SetDirColor. Load-modify-save under one lock (LoadDirColors /
        // SaveDirColors don't lock). `openDirKeys` are the NormDirKeys of the currently-open dirs
        // (process-wide registry live set — so "actively shown" spans all windows).
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirColorMtx };
        EnsureColorSeedLocked();

        auto colors = LoadDirColors();
        const std::unordered_set<std::wstring> openSet(openDirKeys.begin(), openDirKeys.end());
        std::unordered_set<std::wstring> activeColors; // colors OTHER open dirs are currently showing
        for (const auto& [k, h] : colors)
        {
            if (k != key && openSet.find(k) != openSet.end())
            {
                activeColors.insert(h);
            }
        }

        const std::wstring chosen = ChooseDirColor(key, colors, activeColors, g_colorSeed);

        bool found = false; // upsert (chosen == the dir's existing entry if it already had one)
        for (auto& e : colors)
        {
            if (e.first == key)
            {
                e.second = chosen;
                found = true;
                break;
            }
        }
        if (!found)
        {
            colors.emplace_back(key, chosen);
        }
        SaveDirColors(colors); // permanent
        return chosen;
    }

    std::wstring ChooseSessionAutoColor(const std::wstring& sessionId,
                                        const std::vector<std::pair<std::wstring, std::wstring>>& liveSessionColors,
                                        const std::unordered_set<std::wstring>& activeColors)
    {
        // Tab color modes (Individual): the per-SESSION deal — ChooseDirColor's collision-avoiding
        // walk, keyed by the session id over the LIVE sessions' colors instead of the folder map.
        // Deliberately NO disk write and NO dir-colors.json involvement: the pick persists on the
        // SessionInfo record (the caller's registry Update -> sessions.json autosave), so Individual
        // mode never claims folder-palette slots (a mode switch back to per-dir coloring finds the
        // folder map exactly as it left it). The lock is only for the shared color seed.
        std::lock_guard guard{ g_dirColorMtx };
        EnsureColorSeedLocked();
        return ChooseDirColor(sessionId, liveSessionColors, activeColors, g_colorSeed);
    }

    // The user's home directory (%USERPROFILE%) as a NormDirKey — the "default launch dir" the
    // Launch cwd box falls back to when AppSettings::defaultLaunchDir is empty. Resolved ONCE (the
    // env is process-stable) so the predicate below stays effectively pure; empty when the env is
    // unresolvable, which fails OPEN to the classic cwd behavior (no forcing).
    static const std::wstring& HomeDirNormKey()
    {
        static const std::wstring key = [] {
            const DWORD need = ::GetEnvironmentVariableW(L"USERPROFILE", nullptr, 0);
            if (need == 0)
            {
                return std::wstring{};
            }
            std::wstring buf(need, L'\0');
            const DWORD got = ::GetEnvironmentVariableW(L"USERPROFILE", buf.data(), need);
            if (got == 0 || got >= need)
            {
                return std::wstring{};
            }
            buf.resize(got);
            return NormDirKey(buf);
        }();
        return key;
    }

    bool SessionInfersWorkingDir(TabColorMode mode, const SessionInfo& s)
    {
        if (mode == TabColorMode::InferredWorkingDirectory)
        {
            return true; // the global cog opt-in — every session infers
        }
        // The HOME-DIR forcing (Persistence.h): a session LAUNCHED in %USERPROFILE% — the launch
        // box's default when the user didn't pick a directory — almost never WORKS there, so the
        // inference is enabled for that tab in EVERY mode. Exact-dir match only (NormDirKey folds
        // case/slash/trailing variants); a deliberate subfolder launch (~/Desktop) never forces.
        const auto& home = HomeDirNormKey();
        return !home.empty() && NormDirKey(s.workingDir) == home;
    }

    std::wstring EffectiveWorkingDir(TabColorMode mode, const SessionInfo& s)
    {
        // The session's EFFECTIVE working directory — where it semantically WORKS. Only an
        // INFERRING session diverges (SessionInfersWorkingDir: the InferredWorkingDirectory mode,
        // or — in every mode — a session launched in the user's home dir, whose cwd is
        // meaningless) — and only once an inference EXISTS (until then the
        // launch cwd answers, so a fresh session behaves exactly like WorkingDirectory mode).
        // Individual and NoColor modes return the working dir for a deliberately-chosen cwd:
        // their color callers branch on the mode BEFORE any dir grouping, and the inference scan
        // admits exactly the sessions the predicate does, so a dormant (stale) inference from a
        // previous mode never leaks into grouping/display — while a home-dir launch keeps its
        // (still-scanned, fresh) inference in every mode.
        if (!s.inferredWorkingDir.empty() && SessionInfersWorkingDir(mode, s))
        {
            return s.inferredWorkingDir;
        }
        return s.workingDir;
    }

    // Agentmaster (tab color — worktree sharing): canonicalize a color-key dir so a git WORKTREE keys
    // the SAME color as its MAIN repo. If the effective dir sits inside a linked worktree, this returns
    // the primary checkout root (ProcessInspect::ResolveWorktreeMainRoot); otherwise the dir is kept
    // unchanged. Memoized process-wide: the worktree<->repo mapping is a stable property of the on-disk
    // layout (worktrees don't relocate), so it never needs invalidation — the per-dir git walk runs
    // once and every later color resolve is a hash lookup, keeping SessionColorKeyDir cheap on the
    // board/tree rebuild + avoid-set paths that call it across the whole fleet.
    static std::wstring CanonicalWorktreeColorDir(const std::wstring& dir)
    {
        if (dir.empty())
        {
            return dir;
        }
        static std::mutex mtx;
        static std::unordered_map<std::wstring, std::wstring> memo; // NormDirKey(dir) -> main-repo root, or "" == no remap
        const std::wstring key = NormDirKey(dir);
        {
            std::lock_guard guard{ mtx };
            if (const auto it = memo.find(key); it != memo.end())
            {
                return it->second.empty() ? dir : it->second; // "" sentinel -> keep the caller's spelling
            }
        }
        const std::wstring resolved = ResolveWorktreeMainRoot(dir); // "" == not a linked worktree (keep dir)
        {
            std::lock_guard guard{ mtx };
            memo[key] = resolved;
        }
        return resolved.empty() ? dir : resolved;
    }

    std::wstring SessionColorKeyDir(TabColorMode mode, const SessionInfo& s)
    {
        // The dir that KEYS a session's color under `mode` (grouping-color + user-pick fan-out). It is
        // the session's EFFECTIVE work dir, with ONE deliberate transform: a git WORKTREE is
        // canonicalized to its MAIN repo root (CanonicalWorktreeColorDir), so a repo and all its
        // worktrees share ONE color. This is the SINGLE place the color key diverges from
        // EffectiveWorkingDir — which stays worktree-granular for the Explorer-Tree grouping + mechanics
        // (a new session still spawns in the worktree, the tree still lists it under the worktree). A
        // non-worktree dir (main checkout / non-git) is returned unchanged, so the color key ==
        // EffectiveWorkingDir for every non-worktree case (the never-drift property holds there). Every
        // color surface (the tab paint, the avoid-set + fan-out, ResolveSessionColorHex's board/chip/
        // pending) routes through here, so a repo's worktree tabs + cards all agree on the one color.
        return CanonicalWorktreeColorDir(EffectiveWorkingDir(mode, s));
    }

    namespace
    {
        // Agentmaster (SIDE_PANEL.md §2c): the ONE color precedence behind BOTH ResolveSessionColorHex
        // overloads — one copy, so the per-session form and the batch form (a LoadDirColorIndex snapshot)
        // can never resolve a session differently; they differ only in how a key dir's persisted color is
        // looked up.
        //   mode           — the GLOBAL tab-color mode.
        //   s              — the session.
        //   lookupDirColor — callable(const std::wstring& keyDir) -> std::optional<std::wstring>: the key
        //                    dir's persisted dir-colors.json color, or nullopt (GetDirColor, or a
        //                    DirColorIndex::Find).
        //   returns        — "#RRGGBB", or "" under NoColor.
        //   throws         — std::bad_alloc on allocation failure; whatever the lookup throws.
        template <typename LookupDirColor>
        std::wstring ResolveSessionColorHexWith(TabColorMode mode, const SessionInfo& s, const LookupDirColor& lookupDirColor)
        {
            if (mode == TabColorMode::NoColor)
            {
                return {};
            }
            if (mode == TabColorMode::Individual && !s.tabColorHex.empty())
            {
                return s.tabColorHex;
            }
            const std::wstring keyDir = SessionColorKeyDir(mode, s);
            const auto persisted = lookupDirColor(keyDir);
            return persisted ? *persisted : AutoDirColorHex(keyDir);
        }
    }

    std::wstring ResolveSessionColorHex(TabColorMode mode, const SessionInfo& s)
    {
        // The ONE read-side resolution of "what color does this session's tab wear" — shared by the
        // board title band / Sessions-page chip / pending-dots contrast so every surface matches the
        // tab. NoColor ("Remove colors") => EMPTY: the tab wears nothing, so every surface renders
        // its neutral fallback — the persisted colors (dir-colors.json / tabColorHex) are KEPT on
        // disk, just never read. Individual => the session's own persisted color; a session with
        // none dealt yet (or a pre-feature/archived record) falls through to the dir-keyed
        // precedence, matching the tab until its first Individual paint deals one. Dir modes =>
        // persisted dir color, else the deterministic AutoDirColorHex preview (the existing
        // board/chip precedence). The precedence itself lives in ResolveSessionColorHexWith, shared
        // with the batch overload below; this form looks the dir color up with GetDirColor (one
        // dir-colors.json stat + map copy per call — right for one session, not for a whole list).
        return ResolveSessionColorHexWith(mode, s, [](const std::wstring& keyDir) {
            return GetDirColor(keyDir);
        });
    }

    std::wstring ResolveSessionColorHex(TabColorMode mode, const SessionInfo& s, const DirColorIndex& dirColors)
    {
        // The batch form: the same precedence, with the persisted dir color read from the caller's one
        // snapshot (a hash lookup) — what lets the side panel resolve its whole card list from ONE
        // dir-colors.json read instead of one stat + one full map copy per card.
        return ResolveSessionColorHexWith(mode, s, [&dirColors](const std::wstring& keyDir) {
            return dirColors.Find(keyDir);
        });
    }

    std::vector<std::pair<std::wstring, std::wstring>>
    DeCollideDirColors(const std::vector<std::pair<std::wstring, std::wstring>>& entries, uint64_t seed)
    {
        // PURE: make every PALETTE color unique across folders while KEEPING each folder's color where
        // possible (permanence). User picks (off-palette hexes) are kept verbatim and never block a
        // slot; for palette colors, the FIRST folder to use a color keeps it and later duplicates are
        // reassigned to a free palette color (via their probe order). Fixes the v1 collisions (two
        // folders sharing one "% 14" slot) without discarding the folder<->color mapping.
        std::vector<std::pair<std::wstring, std::wstring>> result;
        std::unordered_set<std::wstring> used; // palette colors already claimed
        std::vector<std::wstring> toReassign;
        for (const auto& [k, h] : entries)
        {
            if (!IsAutoPaletteColor(h))
            {
                result.emplace_back(k, h); // user pick — keep verbatim
            }
            else if (used.find(h) == used.end())
            {
                used.insert(h);
                result.emplace_back(k, h); // first folder to use this palette color keeps it
            }
            else
            {
                toReassign.push_back(k); // duplicate palette color — needs a fresh one
            }
        }
        for (const auto& k : toReassign)
        {
            const auto order = ColorProbeOrder(k, seed);
            std::wstring chosen = kAutoPalette[order.front()]; // fallback if the palette is full
            for (const size_t idx : order)
            {
                const std::wstring c = kAutoPalette[idx];
                if (used.find(c) == used.end())
                {
                    chosen = c;
                    break;
                }
            }
            used.insert(chosen);
            result.emplace_back(k, chosen);
        }
        return result;
    }

    void MigrateDirColorsToV2IfNeeded()
    {
        // One-time upgrade of dir-colors.json (v1 -> v2). v1 auto-assigned colors by a bare hash, so
        // distinct folders could COLLIDE on one palette slot (the reported "two folders, same color"
        // bug). v2 keeps the PERMANENT folder<->color mapping but DE-COLLIDES it: every folder keeps
        // its color where possible, and duplicate palette colors are reassigned to free ones (user
        // picks — off-palette — are preserved). Idempotent via the version stamp.
        std::lock_guard guard{ g_dirColorMtx };
        EnsureColorSeedLocked();
        const auto path = AgentmasterStateDir() + L"\\dir-colors.json";
        const auto text = ReadAllUtf8(path);
        if (text.empty())
        {
            return; // nothing persisted yet
        }
        const auto parsed = json::Parse(text);
        if (!parsed || parsed->NumAt(L"version", 1) >= 2)
        {
            return; // already migrated (or unreadable — leave it untouched)
        }
        SaveDirColors(DeCollideDirColors(DeserializeDirColors(text), g_colorSeed)); // rewrites at v2
    }

    namespace
    {
        // The dir-colors.json document: {"version":2,"colors":[{"dir":…,"color":…},...]}.
        //   colors  - the folder → color map, in file order.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value DirColorsDocument(const std::vector<std::pair<std::wstring, std::wstring>>& colors)
        {
            auto root = json::Value::MkObj();
            // v2: the PERMANENT folder<->color map — both auto-assigned and user-picked colors, persisted
            // so a folder keeps its color across restarts. v1 was the same shape but its auto colors could
            // collide; the one-time MigrateDirColorsToV2IfNeeded de-collides on first run.
            root.Set(L"version", json::Value::MkNum(2));
            auto arr = json::Value::MkArr();
            for (const auto& [dir, color] : colors)
            {
                auto o = json::Value::MkObj();
                o.Set(L"dir", json::Value::MkStr(dir));
                o.Set(L"color", json::Value::MkStr(color));
                arr.Push(std::move(o));
            }
            root.Set(L"colors", std::move(arr));
            return root;
        }

        // The folder → color pairs of a parsed dir-colors.json (an entry without both a folder and a color is skipped).
        //   doc     - the parsed document.
        //   returns - the pairs, in file order.
        // Throws std::bad_alloc only.
        std::vector<std::pair<std::wstring, std::wstring>> DirColorsFromDocument(const json::Value& doc)
        {
            std::vector<std::pair<std::wstring, std::wstring>> out;
            if (const auto* arr = doc.Find(L"colors"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& el : arr->arr)
                {
                    if (el.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const auto dir = el.StrAt(L"dir");
                    const auto color = el.StrAt(L"color");
                    if (!dir.empty() && !color.empty())
                    {
                        out.emplace_back(dir, color);
                    }
                }
            }
            return out;
        }
    }

    std::wstring SerializeDirColors(const std::vector<std::pair<std::wstring, std::wstring>>& colors)
    {
        return json::Dump(DirColorsDocument(colors));
    }

    std::vector<std::pair<std::wstring, std::wstring>> DeserializeDirColors(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return DirColorsFromDocument(*parsed);
    }

    json::Value DirColorsRoundTrip(const json::Value& disk)
    {
        return DirColorsDocument(DirColorsFromDocument(disk));
    }

    namespace
    {
        // Agentmaster (perf — the per-card disk read): dir-colors.json used to be READ + PARSED from
        // disk on EVERY GetDirColor / AssignDirAutoColor / SetDirColor call — and GetDirColor runs once
        // per Triage-Board card AND once per Explorer-tree row on EVERY Manager rebuild
        // (ResolveSessionColorHex), plus per tab paint, per Sessions-page chip, per pending-dots contrast
        // pick. At fleet scale that was dozens of open+read+parse round-trips per rebuild on the UI
        // thread (NtCreateFile / ZwQueryFullAttributesFile leaves in the 2026-09-04 release profile).
        // The file is now cached in memory and validated by its (size, mtime) stamp: a call costs ONE
        // GetFileAttributesEx while the file is unchanged, and re-reads only after a write — ours
        // (SaveDirColors invalidates below, so the very next read sees the new map) or another
        // instance's (its stamp changes). An ABSENT file caches as an empty map with a zero stamp, so a
        // fresh profile never pays the read either. Guarded by its own mutex: the callers hold
        // g_dirColorMtx around the read-modify-write sequences (that lock stays the authority over the
        // map's CONTENT); this one only protects the cache slots, and is never held while taking the
        // other, so there is no ordering hazard.
        struct DirColorsCache
        {
            std::vector<std::pair<std::wstring, std::wstring>> colors;
            uint64_t size{ 0 };
            int64_t mtime{ 0 }; // FILETIME ticks of the last write we loaded; 0 == absent
            bool valid{ false };
        };
        std::mutex g_dirColorsCacheMtx;
        DirColorsCache g_dirColorsCache;

        // (size, mtime) of the file, or {0, 0} when it does not exist / cannot be stat'ed (which the
        // cache treats as "empty map" — exactly what a failed ReadAllUtf8 produced before).
        std::pair<uint64_t, int64_t> DirColorsFileStamp(const std::wstring& path)
        {
#ifdef _WIN32
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
            {
                return { 0, 0 };
            }
            const uint64_t size = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            const int64_t mtime = (static_cast<int64_t>(fad.ftLastWriteTime.dwHighDateTime) << 32) | fad.ftLastWriteTime.dwLowDateTime;
            return { size, mtime };
#else
            return { 0, 0 };
#endif
        }
    }

    void SaveDirColors(const std::vector<std::pair<std::wstring, std::wstring>>& colors)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\dir-colors.json", DirColorsDocument(colors), &DirColorsRoundTrip);
        // Invalidate rather than store: the next LoadDirColors re-stats + re-reads, so the cache can
        // never diverge from what actually landed on disk (a failed/partial write included).
        std::lock_guard cacheGuard{ g_dirColorsCacheMtx };
        g_dirColorsCache.valid = false;
    }

    std::vector<std::pair<std::wstring, std::wstring>> LoadDirColors()
    {
        const std::wstring path = AgentmasterStateDir() + L"\\dir-colors.json";
        const auto [size, mtime] = DirColorsFileStamp(path);
        {
            std::lock_guard cacheGuard{ g_dirColorsCacheMtx };
            if (g_dirColorsCache.valid && g_dirColorsCache.size == size && g_dirColorsCache.mtime == mtime)
            {
                return g_dirColorsCache.colors; // unchanged on disk since the last read (or still absent)
            }
        }
        // Stamp changed (or first read): read + parse, then publish under the SAME stamp we observed
        // BEFORE the read — a write landing between the stat and the read moves the stamp again, so
        // the next call re-reads (never a stale map published under a fresh stamp).
        auto colors = (size == 0 && mtime == 0) ? std::vector<std::pair<std::wstring, std::wstring>>{} : DeserializeDirColors(ReadAllUtf8(path));
        {
            std::lock_guard cacheGuard{ g_dirColorsCacheMtx };
            g_dirColorsCache.colors = colors;
            g_dirColorsCache.size = size;
            g_dirColorsCache.mtime = mtime;
            g_dirColorsCache.valid = true;
        }
        return colors;
    }

    std::optional<std::wstring> GetDirColor(const std::wstring& dir)
    {
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirColorMtx };
        for (const auto& [k, color] : LoadDirColors())
        {
            if (k == key)
            {
                return color;
            }
        }
        return std::nullopt;
    }

    std::optional<std::wstring> DirColorIndex::Find(const std::wstring& dir) const
    {
        // Normalize the QUERY exactly as GetDirColor does; the keys were stored normalized by the
        // writers (SetDirColor / AssignDirAutoColor key by NormDirKey), so a case/slash variant of a
        // dir finds the same entry here as there.
        const auto it = byKey.find(NormDirKey(dir));
        if (it == byKey.end())
        {
            return std::nullopt;
        }
        return it->second;
    }

    DirColorIndex LoadDirColorIndex()
    {
        DirColorIndex index;
        // Under the same lock GetDirColor reads under, so the snapshot never sees half of a
        // read-modify-write sequence (the writers hold it across their load + save).
        std::lock_guard guard{ g_dirColorMtx };
        auto colors = LoadDirColors(); // the (size,mtime)-cached map: one stat, a re-read only when the file moved
        index.byKey.reserve(colors.size());
        for (auto& [key, color] : colors)
        {
            // emplace keeps the FIRST color of a repeated key — GetDirColor's first-match rule, so the two
            // lookups agree even on a hand-edited file that lists a folder twice.
            index.byKey.emplace(std::move(key), std::move(color));
        }
        return index;
    }

    void SetDirColor(const std::wstring& dir, const std::optional<std::wstring>& colorHex)
    {
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirColorMtx };
        auto colors = LoadDirColors();
        // Drop any existing entry for this dir, then (when setting) append the new one — this both
        // upserts a color and, for nullopt (a reset), simply removes it.
        std::vector<std::pair<std::wstring, std::wstring>> kept;
        kept.reserve(colors.size() + 1);
        for (auto& entry : colors)
        {
            if (entry.first != key)
            {
                kept.push_back(std::move(entry));
            }
        }
        if (colorHex)
        {
            kept.emplace_back(key, *colorHex);
        }
        SaveDirColors(kept);
    }

    // --- per-directory env overrides (dir-env.json) ---------------------------------------------
    // Same shape + lifecycle as dir-colors.json: a NormDirKey -> env-text map, where env-text is the
    // multi-line NAME=VALUE block the Settings cog's Per-directory tab edits. Merged OVER the global
    // AppSettings.env at spawn time (MergeSessionEnv / ResolveSessionEnv). The cog is the only writer.
    namespace
    {
        // The dir-env.json document: {"version":1,"dirs":[{"dir":…,"env":…},...]}.
        //   entries - the folder → env-text map, in file order.
        //   returns - the document.
        // Throws std::bad_alloc only.
        json::Value DirEnvDocument(const std::vector<std::pair<std::wstring, std::wstring>>& entries)
        {
            auto root = json::Value::MkObj();
            root.Set(L"version", json::Value::MkNum(1));
            auto arr = json::Value::MkArr();
            for (const auto& [dir, env] : entries)
            {
                auto o = json::Value::MkObj();
                o.Set(L"dir", json::Value::MkStr(dir));
                o.Set(L"env", json::Value::MkStr(env));
                arr.Push(std::move(o));
            }
            root.Set(L"dirs", std::move(arr));
            return root;
        }

        // The folder → env-text pairs of a parsed dir-env.json (a folderless or blank entry is skipped).
        //   doc     - the parsed document.
        //   returns - the pairs, in file order.
        // Throws std::bad_alloc only.
        std::vector<std::pair<std::wstring, std::wstring>> DirEnvFromDocument(const json::Value& doc)
        {
            std::vector<std::pair<std::wstring, std::wstring>> out;
            if (const auto* arr = doc.Find(L"dirs"); arr && arr->type == json::Value::Type::Arr)
            {
                for (const auto& el : arr->arr)
                {
                    if (el.type != json::Value::Type::Obj)
                    {
                        continue;
                    }
                    const auto dir = el.StrAt(L"dir");
                    const auto env = el.StrAt(L"env");
                    // A blank (empty OR whitespace-only) env carries no overrides — drop it (a cleared editor
                    // removes the dir; matches SetDirEnv's blank check).
                    bool blank = true;
                    for (const wchar_t c : env)
                    {
                        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
                        {
                            blank = false;
                            break;
                        }
                    }
                    if (!dir.empty() && !blank)
                    {
                        out.emplace_back(dir, env);
                    }
                }
            }
            return out;
        }
    }

    std::wstring SerializeDirEnv(const std::vector<std::pair<std::wstring, std::wstring>>& entries)
    {
        return json::Dump(DirEnvDocument(entries));
    }

    std::vector<std::pair<std::wstring, std::wstring>> DeserializeDirEnv(std::wstring_view text)
    {
        const auto parsed = json::Parse(text);
        if (!parsed)
        {
            return {};
        }
        return DirEnvFromDocument(*parsed);
    }

    json::Value DirEnvRoundTrip(const json::Value& disk)
    {
        return DirEnvDocument(DirEnvFromDocument(disk));
    }

    void SaveDirEnv(const std::vector<std::pair<std::wstring, std::wstring>>& entries)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\dir-env.json", DirEnvDocument(entries), &DirEnvRoundTrip);
    }

    std::vector<std::pair<std::wstring, std::wstring>> LoadDirEnv()
    {
        return DeserializeDirEnv(ReadAllUtf8(AgentmasterStateDir() + L"\\dir-env.json"));
    }

    std::wstring GetDirEnv(const std::wstring& dir)
    {
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirEnvMtx };
        for (const auto& [k, env] : LoadDirEnv())
        {
            if (k == key)
            {
                return env;
            }
        }
        return {};
    }

    void SetDirEnv(const std::wstring& dir, std::wstring_view envText)
    {
        const std::wstring key = NormDirKey(dir);
        std::lock_guard guard{ g_dirEnvMtx };
        auto entries = LoadDirEnv();
        std::vector<std::pair<std::wstring, std::wstring>> kept;
        kept.reserve(entries.size() + 1);
        for (auto& e : entries)
        {
            if (e.first != key)
            {
                kept.push_back(std::move(e));
            }
        }
        // A non-blank block upserts; a blank one simply removes the dir's entry.
        bool blank = true;
        for (const wchar_t c : envText)
        {
            if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
            {
                blank = false;
                break;
            }
        }
        if (!blank)
        {
            kept.emplace_back(key, std::wstring{ envText });
        }
        SaveDirEnv(kept);
    }

    // --- the Claude USER settings.json repository (ENV_VARS.md §8) -------------------------------
    // The user's GLOBAL ~/.claude/settings.json (NOT Agentmaster's own settings.json). cleanupPeriodDays
    // (history retention) lives here; the cog's "Keep Claude history (days)" field reads/writes it.

    static std::mutex& ClaudeUserSettingsMtx()
    {
        static std::mutex m;
        return m;
    }

    // Pretty-print a json::Value with 2-space indentation, so our RMW leaves the user's hand-editable
    // settings.json readable (json::Dump is a single line). Scalars reuse the shared compact dump.
    static void DumpJsonPretty(const json::Value& v, std::wstring& out, int depth)
    {
        const auto indent = [&out](int d) {
            for (int k = 0; k < d; ++k)
            {
                out += L"  ";
            }
        };
        if (v.type == json::Value::Type::Obj)
        {
            if (v.members.empty())
            {
                out += L"{}";
                return;
            }
            out += L"{\n";
            for (size_t k = 0; k < v.members.size(); ++k)
            {
                indent(depth + 1);
                json::detail::Escape(v.members[k].first, out);
                out += L": ";
                DumpJsonPretty(v.members[k].second, out, depth + 1);
                if (k + 1 < v.members.size())
                {
                    out += L',';
                }
                out += L'\n';
            }
            indent(depth);
            out += L'}';
        }
        else if (v.type == json::Value::Type::Arr)
        {
            if (v.arr.empty())
            {
                out += L"[]";
                return;
            }
            out += L"[\n";
            for (size_t k = 0; k < v.arr.size(); ++k)
            {
                indent(depth + 1);
                DumpJsonPretty(v.arr[k], out, depth + 1);
                if (k + 1 < v.arr.size())
                {
                    out += L',';
                }
                out += L'\n';
            }
            indent(depth);
            out += L']';
        }
        else
        {
            json::detail::Dump(v, out); // scalar: null / bool / number / string
        }
    }

    // Resolve <CLAUDE_CONFIG_DIR | %USERPROFILE%\.claude> (mirrors ClaudeProjectsDir's base). "" if unresolved.
    static std::wstring ClaudeConfigBase()
    {
        const auto env = [](const wchar_t* n) -> std::wstring {
            const DWORD need = ::GetEnvironmentVariableW(n, nullptr, 0);
            if (need == 0)
            {
                return {};
            }
            std::wstring buf(need, L'\0');
            const DWORD got = ::GetEnvironmentVariableW(n, buf.data(), need);
            if (got == 0 || got >= need)
            {
                return {};
            }
            buf.resize(got);
            return buf;
        };
        std::wstring base = env(L"CLAUDE_CONFIG_DIR");
        if (base.empty())
        {
            const std::wstring home = env(L"USERPROFILE");
            if (home.empty())
            {
                return {};
            }
            base = home + L"\\.claude";
        }
        return base;
    }

    std::optional<std::wstring> UpsertJsonNumberKey(std::wstring_view existing, std::wstring_view key, std::optional<double> value)
    {
        const std::wstring keyStr{ key };
        json::Value root = json::Value::MkObj();
        bool hasContent = false;
        for (const wchar_t c : existing)
        {
            if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n')
            {
                hasContent = true;
                break;
            }
        }
        if (hasContent)
        {
            const auto parsed = json::Parse(existing);
            if (!parsed || parsed->type != json::Value::Type::Obj)
            {
                return std::nullopt; // non-empty but not an object => refuse to clobber the user's file
            }
            root = *parsed;
        }
        // Drop any existing instance of the key (preserving the order of the rest), then re-add when setting.
        auto& m = root.members;
        m.erase(std::remove_if(m.begin(), m.end(), [&keyStr](const std::pair<std::wstring, json::Value>& kv) { return kv.first == keyStr; }), m.end());
        if (value)
        {
            root.Set(keyStr, json::Value::MkNum(*value));
        }
        std::wstring out;
        DumpJsonPretty(root, out, 0);
        out += L'\n';
        return out;
    }

    std::wstring ClaudeUserSettingsPath()
    {
        const std::wstring base = ClaudeConfigBase();
        return base.empty() ? std::wstring{} : (base + L"\\settings.json");
    }

    std::optional<int64_t> GetClaudeCleanupPeriodDays()
    {
        std::lock_guard guard{ ClaudeUserSettingsMtx() };
        const std::wstring path = ClaudeUserSettingsPath();
        if (path.empty())
        {
            return std::nullopt;
        }
        const auto parsed = json::Parse(ReadAllUtf8(path));
        if (!parsed || parsed->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        const auto* mem = parsed->Find(L"cleanupPeriodDays");
        if (!mem || mem->type != json::Value::Type::Num)
        {
            return std::nullopt;
        }
        return mem->AsI64();
    }

    bool SetClaudeCleanupPeriodDays(std::optional<int64_t> days)
    {
        std::lock_guard guard{ ClaudeUserSettingsMtx() };
        const std::wstring path = ClaudeUserSettingsPath();
        if (path.empty())
        {
            return false;
        }
        const std::optional<double> v = days ? std::optional<double>{ static_cast<double>(*days) } : std::nullopt;
        const auto updated = UpsertJsonNumberKey(ReadAllUtf8(path), L"cleanupPeriodDays", v);
        if (!updated)
        {
            return false; // a non-empty file we couldn't parse — never overwrite it
        }
        return WriteAllUtf8(path, *updated);
    }

    void SeedSessionEnvDefaults()
    {
        auto s = LoadAppSettings();
        if (s.envDefaultsVersion >= kEnvDefaultsVersion)
        {
            return; // already seeded the current set; a default the user deleted stays gone
        }
        auto [newEnv, newVersion] = ApplyEnvDefaults(s.env, s.envDefaultsVersion);
        s.env = std::move(newEnv);
        s.envDefaultsVersion = newVersion;
        SaveAppSettings(s);
    }

    void SeedClaudeCleanupPeriodDaysIfNeeded()
    {
        auto s = LoadAppSettings();
        if (s.claudeCleanupDaysSeeded)
        {
            return; // seeded once already; respect a user who changed/removed it
        }
        // Only write a default when the user hasn't set cleanupPeriodDays themselves (don't override a
        // deliberate value). 36500 ~= 100 years => Claude effectively never purges global history. (0 would
        // be a footgun — in Claude it DISABLES transcript persistence entirely.)
        if (!GetClaudeCleanupPeriodDays().has_value())
        {
            SetClaudeCleanupPeriodDays(36500);
        }
        s.claudeCleanupDaysSeeded = true;
        SaveAppSettings(s);
    }

    void SaveLayout(const ManagerLayout& layout)
    {
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(AgentmasterStateDir() + L"\\layout.json", LayoutDocument(layout), &LayoutRoundTrip);
    }
    ManagerLayout LoadLayout()
    {
        return DeserializeLayout(ReadAllUtf8(AgentmasterStateDir() + L"\\layout.json"));
    }
    void SaveAppSettings(const AppSettings& settings)
    {
        // PERSISTENCE.md §17: through the compatibility layer — a setting a newer build added is kept, and a value this
        // build cannot represent (a newer choice word) stays while this build does not change it; the writer stamp.
        WriteStateDocument(AgentmasterStateDir() + L"\\settings.json", AppSettingsDocument(settings), &AppSettingsRoundTrip);
    }
    AppSettings LoadAppSettings()
    {
        return DeserializeAppSettings(ReadAllUtf8(AgentmasterStateDir() + L"\\settings.json"));
    }

    // Per-window records live one-file-per-window under .agentmaster\windows\ so opening and
    // closing windows never contend on a single document.
    void SaveWindowRecord(const WindowRecord& record)
    {
        if (record.windowId.empty())
        {
            return;
        }
        const auto dir = AgentmasterStateDir() + L"\\windows";
        try
        {
            std::filesystem::create_directories(std::filesystem::path{ dir });
        }
        catch (...)
        {
            // Forensics: no windows\ dir => the WriteAllUtf8 below cannot land => this window's
            // geometry/lens/tab-refs are silently not persisted (Rule #16 "never lose a window").
            LogSwallowedException(L"SaveWindowRecord (create windows dir)");
        }
        // PERSISTENCE.md §17: through the compatibility layer (a newer build's members are kept; the writer stamp).
        WriteStateDocument(dir + L"\\" + record.windowId + L".json", WindowRecordDocument(record), &WindowRecordRoundTrip);
    }

    std::vector<WindowRecord> LoadWindowRecords()
    {
        std::vector<WindowRecord> out;
        try
        {
            const std::filesystem::path dir{ AgentmasterStateDir() + L"\\windows" };
            if (!std::filesystem::exists(dir))
            {
                return out;
            }
            // Collect first, then sort by filename so the order is CANONICAL and STABLE across calls.
            // The WindowEmperor scans this same dir (sorted identically) to map a windowId -> its
            // `-s <idx>` and a reopened window resolves records[idx] for geometry; both must agree on
            // the index, so a deterministic order is load-bearing (PERSISTENCE.md §13.5). directory_
            // iterator order is unspecified, hence the explicit sort.
            std::vector<std::filesystem::path> files;
            for (const auto& entry : std::filesystem::directory_iterator{ dir })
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
                auto w = DeserializeWindowRecord(ReadAllUtf8(f.wstring()));
                if (!w.windowId.empty())
                {
                    out.push_back(std::move(w));
                }
            }
        }
        catch (...)
        {
            // Forensics: a partial/empty list here silently shrinks the reopen set AND the Manager's
            // "Reopen Windows (N)" count — the user's whole saved workspace appears to have vanished.
            LogSwallowedException(L"LoadWindowRecords");
        }
        return out;
    }

    std::optional<WindowRecord> LoadWindowRecord(const std::wstring& windowId)
    {
        if (windowId.empty())
        {
            return std::nullopt;
        }
        try
        {
            const auto path = AgentmasterStateDir() + L"\\windows\\" + windowId + L".json";
            if (!std::filesystem::exists(std::filesystem::path{ path }))
            {
                return std::nullopt;
            }
            auto w = DeserializeWindowRecord(ReadAllUtf8(path));
            if (!w.windowId.empty())
            {
                return w;
            }
        }
        catch (...)
        {
            // Forensics: nullopt reads as "no saved record", so the window starts FRESH and its
            // first autosave overwrites the good record on disk — a silent workspace loss.
            LogSwallowedException(L"LoadWindowRecord");
        }
        return std::nullopt;
    }

    void DeleteWindowRecord(const std::wstring& windowId)
    {
        if (windowId.empty())
        {
            return;
        }
        try
        {
            const std::wstring path = AgentmasterStateDir() + L"\\windows\\" + windowId + L".json";
            std::filesystem::remove(std::filesystem::path{ path });
            // PERSISTENCE.md §17: the record's shadow goes with it (a shadow without its file is never used, but would pile
            // up), and the compatibility layer forgets the file.
            if (const std::wstring shadow = StateBackups::ShadowPathFor(AgentmasterStateDir(), path); !shadow.empty())
            {
                ::DeleteFileW(shadow.c_str());
            }
            ForgetStateDocument(path);
        }
        catch (...)
        {
            // Forensics: a failed delete leaves a stale record that keeps offering a dead window in
            // "Reopen Windows (N)" — the inverse durability bug (a phantom instead of a loss).
            LogSwallowedException(L"DeleteWindowRecord");
        }
    }

    // ---- templates apply ----

    PlanTemplate MakeTemplateFromQueue(const std::wstring& name, const std::vector<QueuedPrompt>& queue)
    {
        PlanTemplate t;
        t.name = name;
        for (const auto& src : queue)
        {
            // Agentmaster (MESSAGING.md §21.65): a voice note still being transcribed has no words yet (its text is empty, its label
            // only says "transcribing"): copied into a template it would be applied later as an EMPTY prompt the runner sends.
            if (src.remoteTranscribing)
            {
                continue;
            }
            QueuedPrompt p;
            p.label = src.label;
            p.text = src.text;
            p.gate = src.gate;
            p.delayMs = src.delayMs;
            p.guardPattern = src.guardPattern;
            p.maxAttempts = src.maxAttempts;
            // id/status/attempts/sentAt are intentionally reset (assigned on apply).
            t.prompts.push_back(std::move(p));
        }
        return t;
    }

    void AppendTemplateToQueue(std::vector<QueuedPrompt>& queue, const PlanTemplate& tmpl)
    {
        for (const auto& src : tmpl.prompts)
        {
            QueuedPrompt p;
            p.id = NewSessionId(); // fresh id so it's unique within the target queue
            p.label = src.label;
            p.text = src.text;
            p.gate = src.gate;
            p.delayMs = src.delayMs;
            p.guardPattern = src.guardPattern;
            p.maxAttempts = src.maxAttempts;
            p.status = PromptStatus::Pending; // never carry a Sent status into a fresh apply
            queue.push_back(std::move(p));
        }
    }
}
