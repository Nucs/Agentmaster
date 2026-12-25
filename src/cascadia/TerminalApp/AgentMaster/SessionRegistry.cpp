// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing and
// the standalone test harness compiles it directly). Includes only what it needs.
#include "SessionRegistry.h"

#include <algorithm>
#include <chrono>
#include <cstdio> // swprintf (the [ups] disposition trace's FNV-1a fingerprint)

#include "BackgroundSessions.h" // FollowBackgroundSessionName (OBSERVER.md §21: a detached background session's title)
#include "ClaudeSpawn.h" // AppendStateLog (the --fork-session source-id-echo suppression trace)
#include "ProcessInspect.h" // ProcessAlive + ProcessStartUnixMs (HOOKS.md "Nested claudes": does the tab's own claude still run)
#include "QueueGlance.h" // QueueGlanceOf — what the queue-less copies carry in place of the queue (SIDE_PANEL.md §2l "By Queue")
#include "Persistence.h" // DeriveForkTitle (OBSERVER.md §21: a `/branch` keeps the tab's name as a fork title)
#include "SessionStore.h" // CarryNoteIntoFork (SESSION_NOTES.md §5: a `/branch` starts with its origin's note, "a fork of <id8>" on top)
#include "TranscriptStore.h" // IsNoiseUserPrompt — keep teammate/control protocol out of the Typed record

namespace
{
    int64_t NowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    // A short single-line label for a captured prompt (mirrors the UI's Add-prompt rule).
    std::wstring MakeLabel(const std::wstring& text)
    {
        std::wstring label = text.substr(0, 56);
        std::replace(label.begin(), label.end(), L'\n', L' ');
        std::replace(label.begin(), label.end(), L'\r', L' ');
        return label;
    }

    // A Flight prompt we injected echoes back as a UserPromptSubmit with the same text. We
    // only treat an incoming prompt as that echo when a matching Flight prompt was Sent very
    // recently (so a stale never-echoed prompt, or a reloaded old one, can't swallow a fresh
    // human message that happens to repeat the text).
    constexpr int64_t kEchoWindowMs = 15000;

    // (FoldCrToLf — the DELIVERY.md RC6 newline-fold for every echo/dedupe text compare — moved to
    // SessionModels.h: the scheduler's Enter-retry draft guard needed the identical fold, and two
    // hand-synced copies of a compare rule is how the RC6 bug happened in the first place.)

    // Agentmaster (DELIVERY_PLAN.md R3 — the [ups] disposition trace): a short FNV-1a fingerprint of
    // a prompt's FOLDED text, so hooks.log can say which message a UserPromptSubmit carried (and two
    // deliveries of the same text read as the same hash) without logging the prompt body itself.
    std::wstring FoldedPromptHash(const std::wstring& foldedText)
    {
        uint32_t h = 2166136261u;
        for (const wchar_t c : foldedText)
        {
            h ^= static_cast<uint32_t>(c);
            h *= 16777619u;
        }
        wchar_t buf[12];
        ::swprintf(buf, 12, L"%08x", h);
        return buf;
    }

    // TabTokenEq (the case-insensitive WT_SESSION/tabToken compare this TU leans on everywhere)
    // moved to SessionModels.h — the restart seam's tabToken fallback needed it too.

    // Agentmaster (DELIVERY.md §22): what ConfirmDeliveredPrompt did, for its caller's log lines and notify.
    struct DeliveryConfirmation
    {
        std::wstring line; // the [delivery-confirmed] line, to be logged once the registry lock is gone ("" = nothing confirmed)
        bool runnerBack{ false }; // the runner took its mode back: a MODE change, so the line belongs in autorunner.log too
    };

    // Agentmaster (DELIVERY.md §22): a message claude reported is the delivery of `p` (PromptBehindMessage found it), although
    // the plain echo match did not claim it. Marks the prompt arrived like that match does, and takes back what a wrong verdict
    // did meanwhile: a Failed prompt is Sent again, and the runner gets back the mode that verdict took — unless something else
    // paused it since (ResumeAfterWrongVerdict judges that by the prompt's id).
    // When claude changed the words, the queue's row takes the message as claude got it, without claude's paste tags: that is
    // what was really said, and the second report of the same message (the transcript's after the hook's, or the reverse) then
    // finds its own words in the row instead of being recorded as another message the user typed.
    //   s           — the session's record, under the registry's lock.
    //   p           — the prompt, an element of s.queue. ⚠ Its text may change here: copy it first where the queued words are
    //                 still needed (the paste journal is keyed by them).
    //   messageText — the message as claude reported it.
    //   seenBy      — where it was seen, for the log line: L"hook" or L"transcript".
    //   returns     — the log line, and whether the runner's mode changed.
    //   throws      — std::bad_alloc on allocation failure only. The prompt is marked arrived before anything can throw.
    DeliveryConfirmation ConfirmDeliveredPrompt(Agentmaster::SessionInfo& s, Agentmaster::QueuedPrompt& p, const std::wstring& messageText, const wchar_t* seenBy)
    {
        using namespace Agentmaster;
        const bool wasFailed = p.status == PromptStatus::Failed;
        p.status = PromptStatus::Sent;
        p.echoed = true;
        DeliveryConfirmation done;
        const AutorunnerMode resumed = ResumeAfterWrongVerdict(s.autorunner, p.id);
        done.runnerBack = resumed != AutorunnerMode::Off;
        const bool rewritten = !PromptTextsEquivalent(p.text, messageText);
        const size_t queuedChars = p.text.size();
        if (rewritten)
        {
            p.text = UnwrapPastedContent(messageText);
            p.label = MakeLabel(p.text);
        }
        done.line = L"[delivery-confirmed] " + ShortId(s.id) + L" prompt " + ShortId(p.id) + L" (" + seenBy + L"): " +
                    (rewritten ? L"claude took it with other words (" + std::to_wstring(queuedChars) + L" chars queued, " + std::to_wstring(p.text.size()) + L" reported) - the queue keeps the message as claude got it" :
                                 std::wstring{ L"its message was reported late" }) +
                    (wasFailed ? L"; it was marked Failed, that is taken back" : L"") +
                    (done.runnerBack ? std::wstring{ L"; autorunner Off -> " } + AutorunnerModeLabel(resumed) + L" (that verdict had paused it)" : std::wstring{}) + L"\n";
        return done;
    }

    // Agentmaster (UI_THREAD.md §10a #4 — the lean reads): is `p` an OPEN prompt — one the SessionScanner can
    // still act on? Pending and the legacy Held wait to be sent; a Sent prompt that is not yet echoed is a
    // delivery the scanner must confirm or judge lost. Everything else is completed history.
    //   p       — a queued prompt.
    //   returns — true for Pending, Held, and Sent-but-unechoed. Never throws.
    bool IsOpenScanPrompt(const Agentmaster::QueuedPrompt& p) noexcept
    {
        using Agentmaster::PromptStatus;
        return p.status == PromptStatus::Pending || p.status == PromptStatus::Held ||
               (p.status == PromptStatus::Sent && !p.echoed);
    }

    // Agentmaster (UI_THREAD.md §10a #4; SIDE_PANEL.md §2c): WHICH members a lean copy leaves out of a
    // stored record. Each lean read names the narrowest kind that still holds everything its caller reads.
    enum class LeanCopyKind : uint8_t
    {
        WithoutQueue, // GetWithoutQueue: the prompt queue only
        Scan, // SnapshotLiveForScan: the queue (refilled with its OPEN prompts) + all four display texts
        Cards, // SnapshotLiveForCards and GetForCards: the queue + lastAssistantText, recap and pendingPasteRefs; pendingInput KEPT
    };

    // Agentmaster (UI_THREAD.md §10a #4): moves the members a lean copy must not copy OUT of a stored session
    // record, and moves them back when it goes out of scope — also when the copy made in between throws.
    // Copying a SessionInfo while its queue (and, per LeanCopyKind, some of its display texts) is parked here
    // copies every other member exactly as Get does, so a member added to SessionInfo later is carried by the
    // lean reads without anyone listing it. std::vector / std::wstring move construction and move assignment
    // are noexcept with std::allocator, so parking and restoring cannot fail; each parked member is cleared
    // after its move, so the copy sees it EMPTY whatever state the move left. Use it only under the registry
    // lock: the members are out of the record while the guard lives.
    class ParkedSessionMembers
    {
    public:
        // Parks `owner.queue` always; lastAssistantText, recap and pendingPasteRefs for the Scan and Cards
        // kinds; pendingInput for the Scan kind only (a card shows the unsent-draft dots, so it needs to know
        // whether a draft exists — the draft is short, unlike the transcript texts).
        //   owner — the stored record; the parked members move out now and back in the destructor.
        //   kind  — which members to park (LeanCopyKind).
        ParkedSessionMembers(Agentmaster::SessionInfo& owner, LeanCopyKind kind) noexcept :
            _owner{ owner },
            _parkTexts{ kind == LeanCopyKind::Scan || kind == LeanCopyKind::Cards },
            _parkPendingInput{ kind == LeanCopyKind::Scan },
            _queue(std::move(owner.queue))
        {
            owner.queue.clear();
            if (_parkTexts)
            {
                _lastAssistantText = std::move(owner.lastAssistantText);
                owner.lastAssistantText.clear();
                _recap = std::move(owner.recap);
                owner.recap.clear();
                _pendingPasteRefs = std::move(owner.pendingPasteRefs);
                owner.pendingPasteRefs.clear();
            }
            if (_parkPendingInput)
            {
                _pendingInput = std::move(owner.pendingInput);
                owner.pendingInput.clear();
            }
        }

        // Puts every parked member back into the stored record (noexcept moves), on the normal path and
        // during unwinding alike.
        ~ParkedSessionMembers()
        {
            _owner.queue = std::move(_queue);
            if (_parkTexts)
            {
                _owner.lastAssistantText = std::move(_lastAssistantText);
                _owner.recap = std::move(_recap);
                _owner.pendingPasteRefs = std::move(_pendingPasteRefs);
            }
            if (_parkPendingInput)
            {
                _owner.pendingInput = std::move(_pendingInput);
            }
        }

        ParkedSessionMembers(const ParkedSessionMembers&) = delete;
        ParkedSessionMembers& operator=(const ParkedSessionMembers&) = delete;

        // The parked queue in its stored order — what the scan copy picks its open prompts from.
        //   returns — a view that is valid until the guard is destroyed. Never throws.
        const std::vector<Agentmaster::QueuedPrompt>& Queue() const noexcept
        {
            return _queue;
        }

    private:
        Agentmaster::SessionInfo& _owner;
        bool _parkTexts; // lastAssistantText, recap and pendingPasteRefs are parked
        bool _parkPendingInput; // pendingInput is parked
        std::vector<Agentmaster::QueuedPrompt> _queue;
        std::wstring _lastAssistantText;
        std::wstring _recap;
        std::wstring _pendingInput;
        std::wstring _pendingPasteRefs;
    };

    // Agentmaster (UI_THREAD.md §10a #4): a copy of a stored record that never copies its prompt queue — the
    // shared body of SessionRegistry::GetWithoutQueue (WithoutQueue), SnapshotLiveForScan (Scan: the four
    // display texts are not copied either, and the copy's queue is refilled with the stored record's OPEN
    // prompts, IsOpenScanPrompt, in their order) and SnapshotLiveForCards + GetForCards (Cards: lastAssistantText,
    // recap and pendingPasteRefs are not copied, pendingInput is; the queue stays empty).
    // The caller must hold the registry mutex: the stored record is a non-const element of the registry's map,
    // reached through a const accessor, and the const_cast lets the parking guard move its members out and
    // back. Every reader of a stored record takes that same mutex, so no thread can observe the parked state.
    //   stored  — the registry's own record.
    //   kind    — which members to leave out (LeanCopyKind).
    //   returns — the lean copy.
    //   throws  — std::bad_alloc; the guard's destructor restores the stored record first.
    Agentmaster::SessionInfo CopyLeanSessionLocked(const Agentmaster::SessionInfo& stored, LeanCopyKind kind)
    {
        auto& owner = const_cast<Agentmaster::SessionInfo&>(stored);
        ParkedSessionMembers parked{ owner, kind };
        Agentmaster::SessionInfo copy = owner; // every member except the parked ones, which read empty right now
        if (kind == LeanCopyKind::Scan)
        {
            for (const auto& p : parked.Queue())
            {
                if (IsOpenScanPrompt(p))
                {
                    copy.queue.push_back(p);
                }
            }
        }
        return copy; // the guard restores the stored members after the return value is built
    }

    // Agentmaster (SIDE_PANEL.md §2l "By Queue"): CopyLeanSessionLocked for the copies that leave the queue out ALTOGETHER, with
    // the queue's glance in its place (SessionInfo::queueGlance), so a card can say how many prompts wait. Every such copy goes
    // through here: one made without it would show a waiting queue as an empty one.
    // Not for the Scan kind, whose copy holds the open prompts themselves. A template because the registry's Record is a private
    // type this file's helpers cannot name.
    //   rec     — the registry's stored record (SessionRegistry::Record). The caller holds the registry mutex.
    //   kind    — WithoutQueue or Cards.
    //   returns — the lean copy with its glance.
    //   throws  — std::bad_alloc; the stored record is intact (see CopyLeanSessionLocked).
    template<typename StoredRecord>
    Agentmaster::SessionInfo CopyWithGlanceLocked(const StoredRecord& rec, LeanCopyKind kind)
    {
        Agentmaster::SessionInfo copy = CopyLeanSessionLocked(rec.Info(), kind);
        copy.queueGlance = rec.Glance(); // after the copy: the queue is parked out of the record while it is made
        return copy;
    }

    // Agentmaster: a session's CONVERSATION-activity freshness — the newest of its real activity
    // signals (an authoritative hook, the transcript mtime, the hook-driven activity anchor).
    // Deliberately EXCLUDES lastObservedUnixMs (which only means "the survey looked at it just now",
    // and would otherwise make whichever id the observer resolved this tick always 'win'). The
    // genuinely-current conversation on a ConPTY always has the freshest such activity, so this is
    // the "newest wins" tiebreaker when two records claim one (tabToken, pid).
    int64_t TabSessionFreshness(const Agentmaster::SessionInfo& s) noexcept
    {
        int64_t f = s.lastHookUnixMs;
        if (s.convLastActivityUnixMs > f)
        {
            f = s.convLastActivityUnixMs;
        }
        if (s.lastActivityUnixMs > f)
        {
            f = s.lastActivityUnixMs;
        }
        return f;
    }
}

namespace Agentmaster
{
    const QueueGlance& SessionRegistry::Record::Glance() const noexcept
    {
        if (!_glance)
        {
            _glance = QueueGlanceOf(_info.queue);
        }
        return *_glance;
    }

    void SessionRegistry::SetRecordChangeSink(RecordChangeSink sink)
    {
        std::lock_guard guard{ _mtx };
        _recordChangeSink = std::move(sink);
    }

    std::vector<std::wstring> SessionRegistry::Ids() const
    {
        std::lock_guard guard{ _mtx };
        return _order;
    }

    void SessionRegistry::_markChanged(const std::wstring& id) noexcept
    {
        try
        {
            RecordChangeSink sink;
            {
                std::lock_guard guard{ _mtx };
                sink = _recordChangeSink;
            }
            if (sink)
            {
                sink(id); // outside the lock: the sink takes its own leaf lock and never calls back in
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: this change is not marked; the store's rolling sweep finds it within about a minute.
            LogSwallowedException(L"SessionRegistry::_markChanged");
        }
    }

    void SessionRegistry::_notify(const SessionInfo& snapshot, HookEvent cause)
    {
        // Agentmaster (SESSIONS_STORE.md §4.3): the fleet store's dirty mark FIRST, so an observer's immediate commit (the
        // engine's write-through of a !live change) finds this record marked.
        _markChanged(snapshot.id);
        std::vector<RegistryObserver> observers;
        {
            std::lock_guard guard{ _mtx };
            observers.reserve(_observers.size());
            for (const auto& o : _observers)
            {
                observers.push_back(o.second);
            }
        }
        for (auto& ob : observers)
        {
            if (ob)
            {
                try
                {
                    ob(snapshot, cause);
                }
                catch (...)
                {
                    // Forensics: a throwing lens observer silently stops THAT window refreshing its
                    // board/tree/tab-dot while the others keep updating — the hardest kind of "the UI
                    // is stale in one window only" report to chase without the throw site.
                    LogSwallowedException(L"SessionRegistry::_notify observer");
                }
            }
        }
    }

    std::wstring SessionRegistry::Upsert(SessionInfo info)
    {
        auto id = info.id;
        SessionInfo snapshot;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): the registry OWNS the settle clocks,
            // so the incoming record's stateChangedAtUnixMs is never trusted — it is usually a snapshot
            // copy, and re-upserting a stale copy must not move the clock either way. A NEW record's
            // current status begins now; a REPLACED record keeps the clock it had unless this upsert
            // changed its status, or flipped it open/archived or launched/dormant (a resume Upserts the
            // archived record back with live=true — exactly the "just changed" moment the hold is for).
            const int64_t settleNow = NowMs();
            if (it == _sessions.end())
            {
                _order.push_back(id);
                info.stateChangedAtUnixMs = settleNow;
            }
            else
            {
                const auto before = CaptureSettleFacts(it->second.Info());
                info.stateChangedAtUnixMs = it->second.Info().stateChangedAtUnixMs;
                StampSettleClock(info, before, settleNow);
            }
            // A prompt arriving with no queue stamp is new input as far as the hold is concerned (a
            // freshly built queue, or one reloaded from disk — the field is transient).
            StampNewlyQueuedPrompts(info.queue, settleNow);
            ApplyPinHold(info); // MESSAGING.md §5.3: a restored / re-upserted pinned live record never lands in Idle
            Record& stored = _sessions[id]; // a new id default-constructs its Record here
            stored.Mut() = std::move(info); // PRESSURE_POINTS.md §6: a replaced record's cached lean copies go with its old content
            // Agentmaster (bounded queue history): a queue persisted before the cap existed (or one
            // carrying a long session's worth of Typed captures) trims on load; the append seams in
            // OnHookEvent / NoteExternalPrompt keep it bounded live. TrimQueueHistory never drops
            // queued WORK — only the oldest completed history (SessionModels.h).
            TrimQueueHistory(stored.Mut().queue);
            snapshot = stored.Info();
        }
        _notify(snapshot, HookEvent::Unknown);
        return id;
    }

    void SessionRegistry::Remove(const std::wstring& id)
    {
        SessionInfo snapshot;
        bool existed = false;
        {
            std::lock_guard guard{ _mtx };
            if (const auto it = _sessions.find(id); it != _sessions.end())
            {
                snapshot = it->second.Info(); // capture BEFORE erase so the notify can identify what left
                existed = true;
            }
            _sessions.erase(id);
            _injectors.erase(id);
            _submitters.erase(id); // PENDING_INPUT.md §9 — same lifetime as the injector
            _pressers.erase(id); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            _lastHumanInput.erase(id);
            // PENDING_INPUT.md §2c: a removed session's pastes can never back a placeholder again —
            // release them (and their share of the fleet-wide cap) with the record. A restore-fresh
            // re-key MOVES the journal to the new id BEFORE this Remove (MovePasteJournal).
            if (const auto jt = _pasteJournals.find(id); jt != _pasteJournals.end())
            {
                for (const auto& e : jt->second)
                {
                    _pasteJournalChars -= (std::min)(_pasteJournalChars, e.text.size());
                }
                _pasteJournals.erase(jt);
            }
            _retiredHostTokens.erase(id); // RETIRED HOSTS: a removed session has no host left to veto
            _order.erase(std::remove(_order.begin(), _order.end(), id), _order.end());
        }
        // Agentmaster: notify like Upsert/Update do — a removal IS a fleet change. Remove was
        // the ONLY data mutator that silently skipped _notify, so a resume-fresh that drops a stale
        // archived record (TerminalPage _LaunchClaudeSession -> Remove(restored->id)) left a GHOST
        // "Archived" row on every OTHER window's observer-driven Manager/Archive list until some
        // unrelated event happened to rebuild it. Fire outside the lock (observers may re-enter). Mark
        // the snapshot not-live so the Scheduler's OnObserved short-circuits instead of trying to
        // advance a session that no longer exists.
        if (existed)
        {
            snapshot.live = false;
            _notify(snapshot, HookEvent::Unknown);
        }
    }

    bool SessionRegistry::Contains(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        return _sessions.find(id) != _sessions.end();
    }

    std::optional<SessionInfo> SessionRegistry::Get(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return std::nullopt;
        }
        return it->second.Info();
    }

    std::vector<SessionInfo> SessionRegistry::Snapshot() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionInfo> out;
        out.reserve(_order.size());
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end())
            {
                out.push_back(it->second.Info());
            }
        }
        return out;
    }

    std::vector<SessionInfo> SessionRegistry::SnapshotLive() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionInfo> out;
        // Size the vector once (UI_THREAD.md §10a #4): growing it by doubling MOVES every record already
        // copied (~30 members each) on each reallocation — ~21% of the scanner thread's time when it used this
        // read. Counting the live records first is a walk over flags, no copies.
        size_t liveCount = 0;
        for (const auto& entry : _sessions)
        {
            if (entry.second.Info().live)
            {
                ++liveCount;
            }
        }
        out.reserve(liveCount);
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end() && it->second.Info().live)
            {
                out.push_back(it->second.Info());
            }
        }
        return out;
    }

    std::optional<SessionInfo> SessionRegistry::GetWithoutQueue(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return std::nullopt;
        }
        return CopyWithGlanceLocked(it->second, LeanCopyKind::WithoutQueue);
    }

    std::optional<SessionInfo> SessionRegistry::GetForCards(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return std::nullopt;
        }
        // The card list's copy kind (LeanCopyKind::Cards), for one record: the parking guard inside
        // CopyLeanSessionLocked moves the queue and the three transcript texts out of the stored record for the
        // length of the copy and puts them back, also when the copy throws.
        return CopyWithGlanceLocked(it->second, LeanCopyKind::Cards);
    }

    std::optional<AgentKind> SessionRegistry::GetKind(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return std::nullopt;
        }
        return it->second.Info().kind;
    }

    std::wstring SessionRegistry::GetTabToken(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        return it == _sessions.end() ? std::wstring{} : it->second.Info().tabToken;
    }

    std::vector<SessionTabBinding> SessionRegistry::LiveTabBindings() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionTabBinding> out;
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end() && it->second.Info().live)
            {
                const SessionInfo& s = it->second.Info();
                out.push_back(SessionTabBinding{ s.id, s.workingDir, s.tabToken });
            }
        }
        return out;
    }

    std::vector<std::wstring> SessionRegistry::ManagedCodexTabTokens() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<std::wstring> out;
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                continue;
            }
            const SessionInfo& s = it->second.Info();
            // The same filter the observer applied to its full snapshot: a codex WE launched (not external),
            // still open, whose ConPTY is known. An external codex stays in the census on purpose.
            if (s.kind == AgentKind::Codex && s.live && !s.external && !s.tabToken.empty())
            {
                out.push_back(s.tabToken);
            }
        }
        return out;
    }

    std::vector<SessionHeadline> SessionRegistry::HeadlinesOf(const std::vector<std::wstring>& ids) const
    {
        std::vector<SessionHeadline> out;
        out.reserve(ids.size()); // before the lock: the one allocation that needs no registry state
        std::lock_guard guard{ _mtx };
        for (const auto& id : ids)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                continue; // unknown (never loaded, or removed): the caller falls back to its own source
            }
            const SessionInfo& s = it->second.Info();
            // (std::max) parenthesized: windows.h's max macro. `started` and `external` ride along for the idle-tab scope's
            // filter (SessionHeadline): two bools, so no reader pays for them.
            out.push_back(SessionHeadline{ s.id, s.title, s.state, s.live, (std::max)(s.lastActivityUnixMs, s.convLastActivityUnixMs), s.started, s.external });
        }
        return out;
    }

    std::vector<SessionPlaceSample> SessionRegistry::PlaceSamples() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionPlaceSample> out;
        out.reserve(_order.size()); // one allocation: a reallocation would move every sample already copied
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                continue;
            }
            const SessionInfo& s = it->second.Info();
            // (std::max) parenthesized: windows.h's max macro.
            out.push_back(SessionPlaceSample{ s.workingDir, s.inferredWorkingDir, (std::max)(s.lastActivityUnixMs, s.convLastActivityUnixMs) });
        }
        return out;
    }

    std::vector<SessionTitleSample> SessionRegistry::TitleSamples() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionTitleSample> out;
        out.reserve(_order.size()); // one allocation: a reallocation would move every sample already copied
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                continue;
            }
            const SessionInfo& s = it->second.Info();
            // The creation stamp says best how new a session is (a new tab the user just opened); a record from before the stamp
            // falls back to its newest activity, so an old but busy session still ranks above a forgotten one. (std::max)
            // parenthesized: windows.h's max macro.
            const int64_t active = (std::max)(s.lastActivityUnixMs, s.convLastActivityUnixMs);
            const int64_t newest = s.createdUnixMs > 0 ? s.createdUnixMs : active;
            out.push_back(SessionTitleSample{ s.id, s.title, s.workingDir, s.inferredWorkingDir, s.live, newest, active });
        }
        return out;
    }

    std::vector<SessionInfo> SessionRegistry::SnapshotLiveForScan() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionInfo> out;
        // Size once, as in SnapshotLive: a reallocation would move every lean record already built.
        size_t liveCount = 0;
        for (const auto& entry : _sessions)
        {
            if (entry.second.Info().live)
            {
                ++liveCount;
            }
        }
        out.reserve(liveCount);
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end() && it->second.Info().live)
            {
                out.push_back(CopyLeanSessionLocked(it->second.Info(), LeanCopyKind::Scan));
            }
        }
        return out;
    }

    std::vector<SessionInfo> SessionRegistry::SnapshotLiveForCards() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionInfo> out;
        // Size once, as in SnapshotLive: a reallocation would move every lean record already built.
        size_t liveCount = 0;
        for (const auto& entry : _sessions)
        {
            if (entry.second.Info().live)
            {
                ++liveCount;
            }
        }
        out.reserve(liveCount);
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end() && it->second.Info().live)
            {
                out.push_back(CopyWithGlanceLocked(it->second, LeanCopyKind::Cards));
            }
        }
        return out;
    }

    std::vector<std::shared_ptr<const SessionInfo>> SessionRegistry::SharedLiveForScan() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<std::shared_ptr<const SessionInfo>> out;
        out.reserve(_order.size()); // pointers only: sizing for every record costs a few KB, never a copy of one
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || !it->second.Info().live)
            {
                continue;
            }
            const Record& rec = it->second;
            if (!rec._scanCopy)
            {
                // Written since its last copy (Record::Mut dropped it), or never copied: ONE lean copy now, shared by every
                // later call until the next write. The SnapshotLiveForScan shape exactly (CopyLeanSessionLocked, Scan).
                rec._scanCopy = std::make_shared<const SessionInfo>(CopyLeanSessionLocked(rec.Info(), LeanCopyKind::Scan));
            }
            out.push_back(rec._scanCopy);
        }
        return out;
    }

    std::vector<std::shared_ptr<const SessionInfo>> SessionRegistry::SharedLiveForCards() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<std::shared_ptr<const SessionInfo>> out;
        out.reserve(_order.size());
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || !it->second.Info().live)
            {
                continue;
            }
            const Record& rec = it->second;
            if (!rec._cardsCopy)
            {
                // As SharedLiveForScan, in the SnapshotLiveForCards shape (CopyLeanSessionLocked, Cards).
                rec._cardsCopy = std::make_shared<const SessionInfo>(CopyWithGlanceLocked(rec, LeanCopyKind::Cards));
            }
            out.push_back(rec._cardsCopy);
        }
        return out;
    }

    std::vector<SessionInfo> SessionRegistry::SnapshotArchivedForCards() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<SessionInfo> out;
        // Sized once, as SnapshotLiveForCards is: a reallocation would move every lean record already built, with the
        // registry mutex held all the while.
        size_t archivedCount = 0;
        for (const auto& entry : _sessions)
        {
            if (!entry.second.Info().live)
            {
                ++archivedCount;
            }
        }
        out.reserve(archivedCount);
        // Insertion order (the _order list), like every other snapshot: the caller sorts by its own order anyway, and a stable
        // input order keeps two queries over an unchanged registry byte-identical.
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it != _sessions.end() && !it->second.Info().live)
            {
                out.push_back(CopyWithGlanceLocked(it->second, LeanCopyKind::Cards)); // the card copy: no queue but its glance, no transcript texts
            }
        }
        return out;
    }

    size_t SessionRegistry::Count() const
    {
        std::lock_guard guard{ _mtx };
        return _sessions.size();
    }

    std::vector<SessionInfo> SessionRegistry::_SupersedeStaleTabSiblings(const std::wstring& winnerId, const std::wstring& tabToken, uint32_t pid, int64_t winnerFreshness)
    {
        std::vector<SessionInfo> archived;
        if (tabToken.empty() || pid == 0)
        {
            return archived; // need a ConPTY id AND a known process to assert "same claude, stale conversation"
        }
        for (auto& [id, rec] : _sessions)
        {
            const SessionInfo& s = rec.Info(); // read-only until the archive below (PRESSURE_POINTS.md §6: Mut() only to write)
            if (id == winnerId || !s.live)
            {
                continue;
            }
            // A DIFFERENT live process on the same WT_SESSION is a child sub-claude that inherited the
            // parent's env (Bash-tool `claude`, `claude -p`, a hook) — a real, concurrent process; never
            // archive it. An unknown-pid (never-observed) sibling IS archivable: it is a stale leftover
            // record of this same conversation lineage, not a live tab.
            if (s.pid != 0 && s.pid != pid)
            {
                continue;
            }
            if (!TabTokenEq(s.tabToken, tabToken))
            {
                continue;
            }
            // Newest wins: a sibling that is genuinely fresher than the confirmed-current conversation
            // is NOT stale — never let a mis-resolved/late observation archive the live conversation.
            if (TabSessionFreshness(s) > winnerFreshness)
            {
                continue;
            }
            // Archiving flips a settle fact (live) — restart the record's settle clock like every other
            // registry seam does (DELIVERY.md §16), so a later revival never inherits a pre-archive anchor.
            SessionInfo& w = rec.Mut(); // the archive writes: the cached lean copies go
            const auto settleBefore = CaptureSettleFacts(w);
            w.live = false;
            StampSettleClock(w, settleBefore, NowMs());
            archived.push_back(w);
        }
        return archived;
    }

    void SessionRegistry::SetClaudeRunsProbeForTests(std::function<bool(uint32_t pid, int64_t startUnixMs)> probe)
    {
        std::lock_guard guard{ _mtx };
        _claudeRunsProbe = std::move(probe);
    }

    bool SessionRegistry::_DropNestedClaudeHook(const HookMessage& msg)
    {
        if (msg.tabToken.empty())
        {
            return false; // no ConPTY named: a background session's or a daemon's hook, which no tab can lose
        }
        // Tokens arrive in any case (TabTokenEq's rule), so both keys are folded; a session id is hex and folds with them.
        const auto fold = [](std::wstring text) {
            for (auto& c : text)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return text;
        };
        const std::wstring token = fold(msg.tabToken);
        const std::wstring pair = fold(msg.sessionId + L"|" + msg.tabToken);

        TabHostClaude host;
        bool hostKnown = false;
        bool otherLiveSession = false;
        std::function<bool(uint32_t, int64_t)> probe;
        {
            std::lock_guard guard{ _mtx };
            if (msg.claudePid == 0)
            {
                return _nestedClaudeSessions.count(pair) != 0; // rule 1
            }
            if (const auto it = _tabHostClaudes.find(token); it != _tabHostClaudes.end())
            {
                hostKnown = true;
                host = it->second;
            }
            else if (msg.insideAnotherClaude)
            {
                for (const auto& [id, rec] : _sessions)
                {
                    const SessionInfo& s = rec.Info();
                    if (s.live && id != msg.sessionId && TabTokenEq(s.tabToken, msg.tabToken))
                    {
                        otherLiveSession = true;
                        break;
                    }
                }
            }
            probe = _claudeRunsProbe;
        }
        // Outside the lock: asking Windows about a process must not hold up every reader of the fleet.
        const auto runs = [&probe](uint32_t pid, int64_t startUnixMs) {
            if (probe)
            {
                return probe(pid, startUnixMs);
            }
            return ProcessAlive(pid) && (startUnixMs == 0 || ProcessStartUnixMs(pid) == startUnixMs);
        };

        bool nested = false;
        if (hostKnown)
        {
            const bool sameClaude = host.pid == msg.claudePid && (host.startUnixMs == 0 || msg.claudeStartUnixMs == 0 || host.startUnixMs == msg.claudeStartUnixMs);
            const bool senderIsOlder = host.startUnixMs != 0 && msg.claudeStartUnixMs != 0 && msg.claudeStartUnixMs < host.startUnixMs;
            nested = !sameClaude && !senderIsOlder && runs(host.pid, host.startUnixMs); // rules 2, 3 and 4
        }
        else
        {
            nested = otherLiveSession; // rule 5: only looked for when the process tree showed a claude above the sender
        }

        if (!nested)
        {
            std::vector<std::pair<std::wstring, TabHostClaude>> all;
            {
                std::lock_guard guard{ _mtx };
                _tabHostClaudes[token] = TabHostClaude{ msg.claudePid, msg.claudeStartUnixMs };
                _nestedClaudeSessions.erase(pair); // the tab's own claude runs this conversation now: its last hook counts
                if (_tabHostClaudes.size() > kTabHostClaudesMax)
                {
                    all.assign(_tabHostClaudes.begin(), _tabHostClaudes.end());
                }
            }
            // Every restart opens a new ConPTY, so entries of ended claudes pile up over a long run. They are judged outside the
            // lock like above; one that changed meanwhile names a newer claude and is left alone.
            for (const auto& [key, old] : all)
            {
                if (!runs(old.pid, old.startUnixMs))
                {
                    std::lock_guard guard{ _mtx };
                    if (const auto it = _tabHostClaudes.find(key); it != _tabHostClaudes.end() && it->second.pid == old.pid && it->second.startUnixMs == old.startUnixMs)
                    {
                        _tabHostClaudes.erase(it);
                    }
                }
            }
            return false;
        }

        bool firstDrop = false;
        {
            std::lock_guard guard{ _mtx };
            if (_nestedClaudeSessions.size() >= kNestedClaudeSessionsMax)
            {
                _nestedClaudeSessions.clear();
            }
            firstDrop = _nestedClaudeSessions.insert(pair).second;
        }
        if (firstDrop)
        {
            AppendStateLog(L"hooks.log", L"[nested-claude] dropped " + std::wstring{ HookEventName(msg.event) } + L" for " + msg.sessionId + L" in ConPTY " + msg.tabToken + L": claude pid " +
                                             std::to_wstring(msg.claudePid) + L" was started from inside this tab's own claude" +
                                             (hostKnown ? L" (pid " + std::to_wstring(host.pid) + L", still running)" : std::wstring{}) +
                                             L" \x2014 the tab keeps its session; later hooks of this run are not logged\n");
        }
        return true;
    }

    void SessionRegistry::OnHookEvent(const HookMessage& msg)
    {
        // Agentmaster (HOOKS.md "Nested claudes"): a claude that an agent runs inside the tab's own claude is a helper, not the
        // tab's conversation. Dropped first and whole: its SessionStart would take the tab away from the session that started it,
        // and a run that resumes a session known here would move that record's state and write this tab's token onto it, which the
        // lanes tick then binds by.
        if (_DropNestedClaudeHook(msg))
        {
            return;
        }

        // Agentmaster (RETIRED HOSTS — RetireHostToken): a hook whose ConPTY WE replaced (a Deactivate parked
        // a fresh connection in the tab, or a Restart started one) is the closing claude's last word about a
        // session that now lives on a different connection. ANY event from it is noise — a SessionEnd would
        // mark a parked tab Done, a Stop/Notification would move its state, and every one of them would
        // write tabToken back to the dead ConPTY (the liveness sweep then finds no pane holding the token).
        // Drop it whole, before every other rule. (The [stale-end] guard below stays for the supersedes we
        // did not retire explicitly — an in-session re-home.) The in-lock re-check further down closes the
        // microsecond window where a retirement lands between this check and the state mutation.
        if (!msg.tabToken.empty())
        {
            bool fromRetiredHost = false;
            {
                std::lock_guard guard{ _mtx };
                fromRetiredHost = _FindRetiredHostTokenLocked(msg.sessionId, msg.tabToken, NowMs()) != nullptr;
            }
            if (fromRetiredHost)
            {
                AppendStateLog(L"hooks.log", L"[retired-host] dropped " + std::wstring{ HookEventName(msg.event) } + L" for " + msg.sessionId + L" from replaced ConPTY " + msg.tabToken + L" (its closing claude \x2014 the session now lives on a new connection)\n");
                return;
            }
        }

        // Agentmaster (duplicate conversations, OBSERVER.md §20): a hook from a tab whose claude runs this
        // conversation while ANOTHER tab hosts it (SetDuplicateConversationHosts). Applying it would write
        // that tab's token onto the record (the liveness sweep then finds the token in no pane of the bound
        // tab and archives the session), a SessionStart from it would MOVE the session off its host (the
        // adoption fan-out binds by token), and its turns would drive the host's state. Drop it whole; log
        // the first drop per (session, tab). A tab stops being a duplicate on the first survey after the
        // host's claude exits or switches conversation, and its hooks count again from then on. A hook for
        // ANOTHER id from the same tab (that tab ran /clear or /resume) is not affected.
        if (!msg.tabToken.empty() && !msg.sessionId.empty())
        {
            bool fromDuplicate = false;
            bool logDrop = false;
            {
                std::lock_guard guard{ _mtx };
                if (_IsDuplicateConversationHostLocked(msg.sessionId, msg.tabToken))
                {
                    fromDuplicate = true;
                    std::wstring key = msg.sessionId + L"|" + msg.tabToken;
                    for (auto& c : key)
                    {
                        if (c >= L'A' && c <= L'Z')
                        {
                            c = static_cast<wchar_t>(c - L'A' + L'a');
                        }
                    }
                    auto [it, inserted] = _duplicateHostDropLogged.emplace(std::move(key), true);
                    logDrop = inserted;
                }
            }
            if (fromDuplicate)
            {
                if (logDrop)
                {
                    AppendStateLog(L"hooks.log", L"[duplicate-host] dropped " + std::wstring{ HookEventName(msg.event) } + L" for " + msg.sessionId + L" from ConPTY " + msg.tabToken + L" (this tab runs the same conversation as the tab that hosts it; its hooks are ignored while both run \x2014 later drops from this tab are not logged)\n");
                }
                return;
            }
        }

        // Agentmaster (--fork-session source-id echo, SessionModels.h SessionInfo::forkParentId): a
        // `claude --resume <src> --fork-session --session-id <new>` fork fires its FIRST SessionStart
        // hook under the SOURCE id <src>, NOT the freshly minted <new> we registered + bound to this
        // ConPTY at launch. Were it processed, the unknown <src> would be adopted as a new session and
        // the bind/re-home path would re-home the fork's tab off <new> onto <src> (the inactive source
        // it branched from), orphaning the real fork — every later hook lands on <new>. Recognize the
        // echo precisely: a LIVE fork session on the SAME ConPTY (the eagerly stamped tabToken) carries
        // forkParentId == <src>. The tabToken match is the discriminator, so a genuinely-open <src> in
        // another tab (its own, different ConPTY) is unaffected. Ignore the event whole — no phantom
        // record, no adoption fan-out. Scoped to SessionStart (rare), so the extra scan is off the
        // hot path. (Mirrors the observer's id resolution, which already prefers --session-id over
        // --resume; the push side needed the same.)
        if (msg.event == HookEvent::SessionStart && !msg.tabToken.empty())
        {
            bool forkSourceEcho = false;
            {
                std::lock_guard guard{ _mtx };
                for (auto& [sid, rec] : _sessions)
                {
                    const SessionInfo& fs = rec.Info(); // read-only unless it is the echo (PRESSURE_POINTS.md §6)
                    // The guard is armed only while the fork's startup echo is still EXPECTED
                    // (!forkEchoConsumed): the echo fires exactly once, so consuming it here lets a
                    // LATER deliberate `/resume <src>` in the fork's tab re-home normally — even on a
                    // fork that never produced content (which keeps forkParentId for the re-fork seam).
                    if (fs.live && !fs.forkParentId.empty() && !fs.forkEchoConsumed &&
                        TabTokenEq(fs.forkParentId, msg.sessionId) &&
                        TabTokenEq(fs.tabToken, msg.tabToken))
                    {
                        rec.Mut().forkEchoConsumed = true; // one-shot: the startup echo has now happened
                        forkSourceEcho = true;
                        break;
                    }
                }
            }
            if (forkSourceEcho)
            {
                AppendStateLog(L"hooks.log", L"[fork-echo] ignored source-id SessionStart " + msg.sessionId + L" (its fork already owns ConPTY " + msg.tabToken + L")\n");
                return;
            }
        }

        // Agentmaster (the summary's conversation chain — SessionInfo::continuedFromId): the /clear END half.
        // Remember which conversation a /clear just ended on this ConPTY, BEFORE the stale-end guard below
        // can drop the event: that guard drops a SessionEnd whose record now names another ConPTY, but the
        // conversation still ENDED on this one. The SessionStart(source "clear") that follows on the same
        // ConPTY pairs with this entry (the START half, inside the main lock below). One entry per ConPTY
        // (a newer /clear there replaces it), expired entries pruned, the oldest dropped past the cap.
        if (msg.event == HookEvent::SessionEnd && msg.source == kHookSourceClear && !msg.tabToken.empty() && !msg.sessionId.empty())
        {
            std::lock_guard guard{ _mtx };
            const int64_t now = NowMs();
            std::erase_if(_recentClearEnds, [&](const RecentClearEnd& e) {
                return now - e.endedAtUnixMs > kRecentClearEndTtlMs || TabTokenEq(e.tabToken, msg.tabToken);
            });
            if (_recentClearEnds.size() >= kRecentClearEndsMax)
            {
                _recentClearEnds.erase(_recentClearEnds.begin());
            }
            _recentClearEnds.push_back(RecentClearEnd{ msg.tabToken, msg.sessionId, now });
        }

        // Agentmaster (restart/re-home stale death notice): a SessionEnd arriving from a ConPTY that is
        // NO LONGER this session's host is the OLD process's dying breath after an in-place "Restart
        // session" (the restart seam re-stamped tabToken to the NEW connection before killing the old
        // one) — or any other supersede. Applying it would mark the freshly-restarted session Done AND
        // steal tabToken back to the dead ConPTY, which the liveness sweep then can't find in the tab
        // (foundSessionConn=false) => the live session is wrongly archived seconds after its restart
        // (the observed [restart] -> [SessionEnd] -> [liveness] dead cascade). Drop the event whole.
        // Scoped to SessionEnd only: other mismatched-token hooks stay accepted — tabToken tracking
        // across an in-session /resume re-home depends on them.
        if (msg.event == HookEvent::SessionEnd && !msg.tabToken.empty())
        {
            bool staleHost = false;
            {
                std::lock_guard guard{ _mtx };
                if (const auto it = _sessions.find(msg.sessionId); it != _sessions.end())
                {
                    const auto& cur = it->second.Info().tabToken;
                    staleHost = !cur.empty() && !TabTokenEq(cur, msg.tabToken);
                }
            }
            if (staleHost)
            {
                AppendStateLog(L"hooks.log", L"[stale-end] ignored SessionEnd for " + msg.sessionId + L" from superseded ConPTY " + msg.tabToken + L" (session now hosted elsewhere \x2014 restarted/re-homed)\n");
                return;
            }
        }

        SessionInfo snapshot;
        bool found = false;
        bool triggerAdvance = false;
        std::wstring upsTrace; // DELIVERY_PLAN.md R3: the [ups] disposition line, filled under the lock, logged after it
        std::wstring mergeTrace; // DELIVERY_PLAN.md R7: the [merge-detected] line (both logs), filled under the lock
        std::wstring holdTrace; // DELIVERY.md §14: the [interrupt-resume] line (both logs), filled under the lock
        std::wstring lineageTrace; // the summary's conversation chain: the [lineage] /clear pairing line, filled under the lock
        std::wstring echoedPromptText; // DELIVERY.md §20: the text of the prompt this UPS echoed — its fill leaves the paste journal after the lock
        DeliveryConfirmation confirmed; // DELIVERY.md §22: the prompt the second look found behind this UPS; its line is logged after the lock
        // SESSION_NOTES.md §5: a `/branch` recognized below (the conversation it branched from, and the branch) — its note is
        // carried AFTER the lock: the session store reads and writes files, never under the registry's lock.
        std::wstring branchNoteFrom;
        std::wstring branchNoteTo;

        {
            std::lock_guard guard{ _mtx };
            // Agentmaster (RETIRED HOSTS): the race belt for the pre-check at the top — a Deactivate/Restart
            // that retired this hook's host AFTER that check but before this lock. Silent: the window is
            // microseconds wide and the pre-check logs every ordinary drop.
            if (!msg.tabToken.empty() && _FindRetiredHostTokenLocked(msg.sessionId, msg.tabToken, NowMs()) != nullptr)
            {
                return;
            }
            auto it = _sessions.find(msg.sessionId);
            if (it == _sessions.end())
            {
                // A SessionStart may race ahead of our own Upsert (or arrive for a session
                // we restored without re-registering). Create a minimal record rather than
                // dropping authoritative state. Any other event for an unknown session is
                // ignored (we have no connection to bind it to).
                if (msg.event != HookEvent::SessionStart)
                {
                    return;
                }
                SessionInfo created;
                created.id = msg.sessionId;
                created.workingDir = msg.cwd;
                created.state = SessionState::Idle;
                // A hook means a real claude is running, so this session is OPEN (live), not
                // archived — it belongs on the Triage Board immediately.
                created.live = true;
                // Mark it external/observe-only; the adoption handler (fired below, outside
                // the lock) tries to bind it to its ConPTY for full control.
                created.external = true;
                // Agentmaster (adopt/re-home autorunner default — SetDefaultAutorunnerMode): a record
                // minted HERE is a NEW session (a hand-typed adopted claude, or the NEW conversation id
                // an in-session /clear or /resume mints on a re-homed tab), so it gets the same cog
                // default MODE the launch seam stamps on a new session (a restored one keeps its own
                // persisted mode) — it used to default Off, silently exempting exactly these sessions
                // from the Tests Autorunner. Config only, creation only; never SessionState.
                created.autorunner.mode = _defaultAutorunnerMode;
                // The STATE SETTLE clock (DELIVERY.md §16): a record created here is a session whose
                // current status begins now — an adopted claude's queue waits out a full window first.
                created.stateChangedAtUnixMs = NowMs();
                _order.push_back(msg.sessionId);
                it = _sessions.emplace(msg.sessionId, Record{ std::move(created) }).first;
            }

            // PRESSURE_POINTS.md §6: every hook writes the record (hookWired, lastHookUnixMs just below), so it is taken for
            // writing at once — its cached lean copies go, and the next per-pass read copies it again.
            auto& s = it->second.Mut();
            // Captured BEFORE the ordered transition below, so a real status change restarts the settle
            // clock (DELIVERY.md §16) while a no-op transition — a stale or type-ahead Stop that keeps the
            // state, a duplicate UserPromptSubmit on a Running turn — leaves it alone.
            const auto settleBefore = CaptureSettleFacts(s);
            // Provenance (Fleet Observer, OBSERVER.md §9): a hook is the authoritative PUSH. Record
            // that this session is hook-wired this run + when the last push arrived, so the observer
            // can LOG provenance (push vs pull) without ever overriding state.
            s.hookWired = true;
            s.lastHookUnixMs = (msg.ts != 0) ? msg.ts : NowMs();
            // Remember the hosting ConPTY (WT_SESSION) from EVERY hook — the stable tab identity the
            // app reconciles against (survives an in-session /resume that changes the session id).
            if (!msg.tabToken.empty())
            {
                s.tabToken = msg.tabToken;
            }
            // Agentmaster (the summary's conversation chain — SessionInfo::continuedFromId): a SessionStart
            // whose payload source is "clear" IS a /clear — a NEW conversation id on the SAME claude process
            // and ConPTY. Pair it with the conversation it replaced and record the link ONCE, so the summary
            // can list the conversation the /clear left behind: no transcript records it, and a /resume
            // switches the id the same way while continuing nothing — the hook's source is the only proof.
            // Recorded HERE rather than on the tab re-home: the Fleet Observer can re-home the tab before
            // this hook lands. The pairing, in order of certainty:
            //   1. EXACT — the conversation whose SessionEnd(reason "clear") just arrived on this ConPTY
            //      (_recentClearEnds; Claude finishes the old conversation's SessionEnd hooks first). The
            //      entry is consumed: one /clear ends one conversation.
            //   2. FALLBACK (that SessionEnd was lost — a forwarder killed at its timeout) — the OTHER record
            //      carrying this ConPTY: a live one beats an archived one (an archived record may still
            //      carry the token of an earlier conversation in the same tab), then the most recent
            //      hook/activity.
            // No candidate => no link (never guess).
            if (msg.event == HookEvent::SessionStart && msg.source == kHookSourceClear &&
                !msg.tabToken.empty() && s.continuedFromId.empty())
            {
                std::wstring predecessorId;
                bool exact = false;
                const int64_t now = NowMs();
                for (auto e = _recentClearEnds.begin(); e != _recentClearEnds.end(); ++e)
                {
                    if (TabTokenEq(e->tabToken, msg.tabToken) && e->sessionId != s.id && now - e->endedAtUnixMs <= kRecentClearEndTtlMs)
                    {
                        predecessorId = e->sessionId;
                        exact = true;
                        _recentClearEnds.erase(e); // consumed: the iterator is not used again
                        break;
                    }
                }
                if (predecessorId.empty())
                {
                    const SessionInfo* predecessor = nullptr;
                    const auto rank = [](const SessionInfo& x) {
                        return std::make_pair(x.live ? 1 : 0, std::max(x.lastHookUnixMs, x.lastActivityUnixMs));
                    };
                    for (const auto& [sid, otherRec] : _sessions)
                    {
                        const SessionInfo& other = otherRec.Info();
                        if (sid == s.id || !TabTokenEq(other.tabToken, msg.tabToken))
                        {
                            continue;
                        }
                        if (predecessor == nullptr || rank(other) > rank(*predecessor))
                        {
                            predecessor = &other;
                        }
                    }
                    if (predecessor != nullptr)
                    {
                        predecessorId = predecessor->id;
                    }
                }
                if (!predecessorId.empty())
                {
                    s.continuedFromId = predecessorId;
                    s.continuedVia = std::wstring{ kHookSourceClear };
                    lineageTrace = L"[lineage] " + ShortId(s.id) + L" continues " + ShortId(predecessorId) +
                                   L" (/clear on ConPTY " + msg.tabToken +
                                   (exact ? L", paired by its SessionEnd(clear))\n" : L", no SessionEnd(clear) seen: paired by the ConPTY's other record)\n");
                }
            }
            // Agentmaster (OBSERVER.md §21 — `/branch`): a SessionStart whose payload source is "fork" on a ConPTY that hosts
            // ANOTHER conversation is a branch made in place: Claude Code 2.1.322's `/branch [name]` copies the conversation and
            // switches the SAME claude to the copy, so the tab re-homes to the new id like after a /clear (the adoption fan-out
            // below binds it by this token). A re-home gives a record that has no title the FOLDER's name, so the tab lost the
            // name the user knew it by; instead the branch takes the conversation it branched from's title as a fork title
            // (DeriveForkTitle: "gaprush" -> "gaprush (fork)"), the name Agentmaster's own Fork gives a fork. That conversation
            // is the OTHER record holding this ConPTY (a live one before an archived one, then the most recent — the /clear
            // fallback's rank). Applied while the record's title is empty (the hook came first: it just minted the record), or
            // still exactly the folder name a bind derived for it (the Fleet Observer came first: titleDerivedAtBind) — never
            // over a title somebody chose. The hosting window re-pins its tab from the registry on the notify that follows.
            // Every other "fork" start is left alone: Agentmaster's own forks and re-forks are titled at launch, and a Claude
            // Code background job has no ConPTY of ours (no tabToken).
            if (msg.event == HookEvent::SessionStart && msg.source == kHookSourceFork && !msg.tabToken.empty() &&
                (s.title.empty() || (!s.titleDerivedAtBind.empty() && s.title == s.titleDerivedAtBind)))
            {
                const SessionInfo* origin = nullptr;
                const auto rank = [](const SessionInfo& x) {
                    return std::make_pair(x.live ? 1 : 0, std::max(x.lastHookUnixMs, x.lastActivityUnixMs));
                };
                for (const auto& [sid, otherRec] : _sessions)
                {
                    const SessionInfo& other = otherRec.Info();
                    if (sid == s.id || other.title.empty() || !TabTokenEq(other.tabToken, msg.tabToken))
                    {
                        continue;
                    }
                    if (origin == nullptr || rank(other) > rank(*origin))
                    {
                        origin = &other;
                    }
                }
                if (origin != nullptr)
                {
                    s.title = DeriveForkTitle(origin->title);
                    s.titleDerivedAtBind.clear(); // the title is chosen now: a later bind keeps it
                    lineageTrace += L"[branch] " + ShortId(s.id) + L" branched in place from " + ShortId(origin->id) + L" (SessionStart fork on ConPTY " + msg.tabToken +
                                    L"): its tab keeps the name as \x201C" + s.title + L"\x201D\n";
                    // SESSION_NOTES.md §5 (the user's request of 2026-11-19, "When user forks (anywhere) a session, copy the note
                    // to the forked session but prepend it with 'a fork of <8 char sessid>'"): a /branch is a fork too.
                    branchNoteFrom = origin->id;
                    branchNoteTo = s.id;
                }
            }
            // Agentmaster (--fork-session source-id echo): this hook is for the session's OWN id, so the
            // fork has settled past its startup window (where it echoed the SOURCE id). Retire the
            // one-shot echo guard — a LATER deliberate in-session /resume back to that exact source id
            // should re-home normally, not be mistaken for the (already-passed) startup echo.
            s.forkEchoConsumed = true;
            // The RE-FORK link (forkParentId) is retired separately, and only by an own-id hook that
            // proves the fork PRODUCED CONTENT (its own transcript exists now, so it must be resumed,
            // never re-forked). SessionStart and SessionEnd prove nothing of the sort — a relaunch of a
            // still-transcript-less fork fires SessionStart, and the dying process fires SessionEnd —
            // and clearing on them destroyed the link exactly when the restart/restore re-fork seams
            // needed it (a restarted never-messaged fork came back as an EMPTY conversation).
            if (!s.forkParentId.empty() &&
                msg.event != HookEvent::SessionStart && msg.event != HookEvent::SessionEnd)
            {
                s.forkParentId.clear();
            }
            // Ordered transition (HookEvents.h): stale-Stop + type-ahead aware. The wire `ts` is
            // the hook's FIRE time — events can arrive out of order (the Stop forwarder does
            // transcript work first), and a prompt typed mid-turn produces a follow-on turn with
            // NO further UserPromptSubmit — both used to wrongly land WaitingForInput mid-turn.
            const auto ordered = NextSessionStateOrdered(s.state, msg, s.turns);
            s.state = ordered.state;
            ApplyPinHold(s); // MESSAGING.md §5.3: a hook that normalizes a pinned live session to Idle (a SessionStart) holds it in Waiting
            // Stamped with the registry's ARRIVAL clock, not the hook's wire ts: the hold must measure
            // from when WE learned of the change (the send-spacing lesson — never trust a wire-derived
            // time to gate a send), and arrival can only start the window later, never earlier.
            StampSettleClock(s, settleBefore, NowMs());
            // Agentmaster (the COMPACTION WINDOW — HOOKS.md "Compaction"): PreCompact OPENS it (the
            // scanner's CompactionInFlight then keeps the silent 1-3+ minute summarization from reading
            // as a finished turn); PostCompact CLOSES it, and so does anything that proves the window is
            // over or moot — the trailing SessionStart (compact or otherwise), SessionEnd, a Stop (real or
            // a synthesized release; a real one cannot overtake the PreCompact that follows it, because
            // claude AWAITS a Stop hook — it may block the stop — before it runs a queued /compact), or an
            // API-error synth (a failed compaction). Deliberately NOT a
            // UserPromptSubmit: a message the user types during a compaction fires its hook, but claude is
            // still compacting, so the window must keep holding the reconcilers.
            if (msg.event == HookEvent::PreCompact)
            {
                s.compactingSinceUnixMs = (msg.ts != 0) ? msg.ts : NowMs();
            }
            else if (msg.event == HookEvent::PostCompact || msg.event == HookEvent::SessionStart ||
                     msg.event == HookEvent::SessionEnd || msg.event == HookEvent::Stop || msg.apiError ||
                     msg.turnCutOff) // a cut-off turn: whatever compaction was in flight died with its process
            {
                s.compactingSinceUnixMs = 0;
            }
            // Agentmaster (API-error triage): preserve the failure reason WHILE in Error so the
            // Triage-Board Error card can show what died (the scanner's recon-error synth carries it on
            // the apiError message); clear it the instant the session leaves Error (recovery), so a
            // recovered/normal card never shows a stale error. Only the apiError synth sets these —
            // and, since 2026-10-09, the CUT-OFF synth (msg.turnCutOff, HOOKS.md "Cut-off turns"), whose
            // message says that the last turn did not finish and whose status is 0 (no HTTP code).
            if (msg.apiError || msg.turnCutOff)
            {
                s.errorMessage = msg.errorMessage;
                s.errorStatus = msg.errorStatus;
                // A fresh Error entry consumes any stale manual dismissal (the triage "Move to
                // Idle/Done" on a PRIOR error): this error is a new fact the user hasn't acked, so
                // the scanner's dismissal gate must never suppress it off a leftover flag (e.g. a
                // rewind back onto an undismissed error after an earlier one was dismissed).
                s.errorDismissed = false;
            }
            else if (s.state != SessionState::Error)
            {
                s.errorMessage.clear();
                s.errorStatus = 0;
            }
            // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"): a session that is Running has a
            // turn in a live process (a real prompt, the scanner's recon-run off fresh transcript lines,
            // or claude's own working heartbeat). Whatever turn was in flight when the record was last
            // restored is behind it, so the restore-time hint is spent. Cleared on EVERY path into
            // Running, on purpose: left standing, it would turn the NEXT at-rest moment of the new turn
            // (a permission prompt, a bare prompt after an Esc) into a false "cut off".
            // Not cleared by SessionStart / SessionEnd / a Stop: none of them proves that a turn ran.
            if (s.state == SessionState::Running)
            {
                s.midTurnAtRestore = false;
            }
            if (msg.ts > s.lastActivityUnixMs)
            {
                s.lastActivityUnixMs = msg.ts; // monotonic: a stale event must not regress the decay anchor
            }
            // Agentmaster (⚡ server-cache hint): the API-turn evidence stamp — the same monotonic
            // wire-ts discipline as the decay anchor above, but ONLY for events that mean Claude just
            // made a real API request (IsApiTurnEvidence: never SessionStart/SessionEnd, never a
            // synthesized quiescent Stop). Keeping the two timestamps apart is the whole point: the
            // anchor is "when did this card last demand attention" (SessionStart + the UI triage
            // moves stamp it), this is "when was the server-side prompt cache last touched"
            // (ServerCacheStillWarm reads it) — conflating them showed ⚡ on adopt/launch/promote.
            if (msg.ts > s.lastTurnUnixMs && IsApiTurnEvidence(msg))
            {
                s.lastTurnUnixMs = msg.ts;
            }
            // Agentmaster (MOST RECENT sort): the two TURN-BOUNDARY stamps — the PUSH half (the observer's
            // transcript-tail read + the scanner's pull-echo are the pull half; every writer is a monotonic
            // MAX so none regresses another). START = a prompt-CARRYING UserPromptSubmit — the same
            // condition that stamps turns.lastPromptUnixMs (an EMPTY twin / the recon-run synth is
            // state-only). END = a REAL Stop — never a synthesized quiescent one, which is
            // reconciliation-timed, not turn-timed (the interrupt's end is stamped from the marker's own
            // line by the tail read instead). Tool events deliberately touch NEITHER: that is the whole
            // difference from lastTurnUnixMs above and from MOST ACTIVE.
            if (msg.event == HookEvent::UserPromptSubmit && !msg.promptText.empty() && msg.ts > s.turnStartUnixMs)
            {
                s.turnStartUnixMs = msg.ts;
            }
            if (msg.event == HookEvent::Stop && !msg.quiescentStop && msg.ts > s.turnEndUnixMs)
            {
                s.turnEndUnixMs = msg.ts;
            }
            // Agentmaster (MOST RECENT sort — the NEEDS-APPROVAL EDGES, SessionInfo::needsApprovalEdgeUnixMs; the user's request
            // of 2026-11-21): the session started asking for an approval, or was answered, so it ranks as just active. Judged
            // HERE, after the ordered transition and the pin hold, because this is the one place every state change of the
            // machine lands — the push hooks and every scanner synth (recon-block, recon-resume and their presence twins,
            // recon-stop) alike; an Upsert (a restore) or an Update (a triage move) never changes the state through it, so
            // neither can stamp. IsNeedsApprovalEdge keeps out the changes that are no answer (a dormant or archived record,
            // SessionEnd, a cut-off verdict). The instant is the event's fire time (a synth's ts is its own detection time),
            // the arrival for an old forwarder's ts-less line; a monotonic MAX like the turn stamps, so a late hook never
            // moves the key back. No notify of its own: the hook's notify below carries it (and the fleet store saves it).
            if (IsNeedsApprovalEdge(settleBefore.state, s, msg))
            {
                const int64_t edgeAt = (msg.ts != 0) ? msg.ts : NowMs();
                if (edgeAt > s.needsApprovalEdgeUnixMs)
                {
                    s.needsApprovalEdgeUnixMs = edgeAt;
                }
            }
            if (s.workingDir.empty() && !msg.cwd.empty())
            {
                s.workingDir = msg.cwd;
            }
            if (msg.event == HookEvent::Stop && !ordered.staleStop)
            {
                // A stale Stop describes an OLDER turn — its question bit must not overwrite the
                // current turn's (the duplicate [Stop][Stop] pairs a slow forwarder produces).
                s.lastMessageWasQuestion = msg.lastMessageIsQuestion;
            }

            // The Auto Testing reflects EVERY message a session received. A UserPromptSubmit is
            // either the echo of a prompt WE just injected (suppress it — it is already in the
            // queue as Sent), or a prompt the human typed straight into the ConPTY (record it
            // as a Sent/Typed entry so the Auto Testing's "sent" summary is complete) — UNLESS it
            // is machine-injected protocol/control traffic (IsNoiseUserPrompt, the SAME filter the
            // scanner's back-fill applies at SessionScanner.cpp): a TEAMMATE-message delivery fires
            // a REAL UserPromptSubmit on the lead ("Another Claude session sent a message:\n
            // <teammate-message …>" — measured live, one per teammate report/idle notification), and
            // recording each as a "typed" prompt filled the SENT list (and sessions.json) with
            // protocol spam nobody typed. The STATE transition above is untouched — the wake turn is
            // real — only the Typed RECORD is filtered; the echo scan still runs first so an
            // injected prompt's pickup bookkeeping can never be skipped.
            if (msg.event == HookEvent::UserPromptSubmit && !msg.promptText.empty())
            {
                const int64_t now = NowMs();
                bool isEcho = false;
                // Newline-fold BOTH sides (DELIVERY.md RC6): a \r-composed multi-line prompt is
                // injected \n-folded (BuildPromptFill), so its echo can only match folded. Folded
                // once per event, per candidate — the scan is bounded by the Sent-unechoed set.
                const std::wstring echoFolded = FoldCrToLf(msg.promptText); // the [ups] fingerprint's input (unchanged: two deliveries of the same BYTES share a hash)
                // DELIVERY.md §15: the MATCH uses the full compare key instead — invisible characters
                // dropped + NFC on top of the fold. The prompt was pasted SANITIZED (claude's own
                // invisible-character rule, PromptFillBody) and claude submits the NFC form its editor
                // holds, so the echo of a prompt carrying a ZWSP, a stray RLM or non-canonical Hebrew
                // niqqud differs from p.text byte-wise; an exact compare left such a prompt unechoed
                // forever — the lost-send verdict's Failed + autorunner pause on a DELIVERED prompt.
                const std::wstring echoKey = NormalizePromptTextForCompare(msg.promptText);
                for (auto& p : s.queue)
                {
                    if (p.origin == PromptOrigin::Autorun && p.status == PromptStatus::Sent && !p.echoed &&
                        p.sentAtUnixMs != 0 && (now - p.sentAtUnixMs) >= 0 &&
                        (now - p.sentAtUnixMs) < kEchoWindowMs && NormalizePromptTextForCompare(p.text) == echoKey)
                    {
                        p.echoed = true; // consume exactly one echo per injected prompt
                        isEcho = true;
                        echoedPromptText = p.text; // §20: copied, not referenced — the queue may change once the lock is gone
                        break;
                    }
                }
                // DELIVERY.md §22 — the SECOND LOOK. The scan above knows a delivery by its exact words, within seconds
                // of the send. A delivered prompt can come back otherwise: with other words (the box held a paste label,
                // and claude put the paste in its place), or late, when a verdict has already called it lost. Judged by
                // that scan alone such a message was recorded as typed by the user, and the prompt it was — Failed, with
                // the runner Paused behind it. BEFORE the merge classifier on purpose: a verified commit sent the prompt
                // alone, so more text around it is claude's doing, never the user's draft.
                if (!isEcho && !IsNoiseUserPrompt(msg.promptText))
                {
                    if (QueuedPrompt* const p = PromptBehindMessage(s.queue, msg.promptText, msg.ts != 0 ? msg.ts : now))
                    {
                        isEcho = true;
                        echoedPromptText = p->text; // the words that were PASTED: the row may take claude's words below
                        confirmed = ConfirmDeliveredPrompt(s, *p, msg.promptText, L"hook");
                    }
                }
                // Agentmaster (DELIVERY_PLAN.md R7 — the MERGE classifier): a non-echo message that
                // ENDS WITH an awaited Sent+unechoed prompt's text is a MERGED submit — pre-existing
                // box content + our pasted prompt committed as ONE message (Incident 3's 4205-char
                // Typed row, DELIVERY.md §11). The transcript row IS the proof, so the verdict is
                // immediate (no reason to wait out the lost-send settle): the prompt is Failed (it
                // never became ITS OWN message; `echoed` stays false), the autorunner pauses (the
                // stop-on-error idiom — the queue past a mangled step is suspect), and the merged
                // message still records as the Typed row it really is. Same candidate window as the
                // echo scan.
                std::wstring mergedPromptId;
                if (!isEcho)
                {
                    for (auto& p : s.queue)
                    {
                        if (p.origin == PromptOrigin::Autorun && p.status == PromptStatus::Sent && !p.echoed &&
                            p.sentAtUnixMs != 0 && (now - p.sentAtUnixMs) >= 0 &&
                            (now - p.sentAtUnixMs) < kEchoWindowMs && PromptSwallowedByMessage(msg.promptText, p.text))
                        {
                            p.status = PromptStatus::Failed;
                            // The INTERRUPT HOLD (DELIVERY.md §14): a backstop pause is STICKY — it cancels any
                            // pending resume, or this very (merged) message would un-pause it below. §22: and it
                            // leaves its record, so the surfaces can say why the runner is Paused.
                            PauseForUndeliveredPrompt(s.autorunner, p.id);
                            mergedPromptId = p.id;
                            mergeTrace = L"[merge-detected] " + ShortId(msg.sessionId) + L" prompt " + ShortId(p.id) +
                                         L" \"" + p.label + L"\" swallowed into a " + std::to_wstring(msg.promptText.size()) +
                                         L"-char message (pre-existing box content + the pasted prompt submitted as ONE - marked Failed, autorunner paused)\n";
                            break;
                        }
                    }
                }
                const bool isNoise = !isEcho && IsNoiseUserPrompt(msg.promptText);
                if (!isEcho && !isNoise)
                {
                    QueuedPrompt typed;
                    typed.id = L"typed-" + std::to_wstring(now) + L"-" + std::to_wstring(_typedSeq++);
                    typed.text = UnwrapPastedContent(msg.promptText); // the words, not claude's paste tags (DELIVERY.md §21): shown, copied, sent again
                    typed.label = MakeLabel(typed.text);
                    typed.status = PromptStatus::Sent;
                    typed.origin = PromptOrigin::Typed;
                    typed.echoed = true; // it IS the message; no further echo expected
                    typed.attempts = 1;
                    typed.sentAtUnixMs = now;
                    s.queue.push_back(std::move(typed));
                    TrimQueueHistory(s.queue); // bounded history: only the OLDEST completed entries drop, never queued work
                }
                // Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): a REAL message — the human's typed
                // prompt (recorded as Typed above) or the echo of a prompt they Send-now'd — is "the user's
                // next message" after an interrupt, so a parked autorunner RESUMES to the mode it held
                // (ResumeInterruptHold; while held, mode is Off, so the only sends that can produce an
                // echo are the user's own). Never on protocol noise (a teammate delivery is not the user
                // talking), never when this very message drew the MERGE verdict above (a backstop pause
                // wins — it cleared the hold), and never for a UPS whose fire time predates the marker
                // (a late-forwarded submit of the very turn the user killed).
                if (mergedPromptId.empty() && (isEcho || !isNoise))
                {
                    const AutorunnerMode resumed = ResumeInterruptHold(s.autorunner, msg.ts);
                    if (resumed != AutorunnerMode::Off)
                    {
                        holdTrace = L"[interrupt-resume] " + ShortId(msg.sessionId) + L" autorunner Off -> " + AutorunnerModeLabel(resumed) +
                                    (isEcho ? L" (your message arrived - the Send-now echo)\n" : L" (your message arrived)\n");
                    }
                }
                upsTrace = L"[ups] " + ShortId(msg.sessionId) + L" chars=" + std::to_wstring(msg.promptText.size()) +
                           L" hash=" + FoldedPromptHash(echoFolded) +
                           (isEcho ? L" -> echo consumed" :
                                     (isNoise ? L" -> noise (not recorded)" :
                                                (!mergedPromptId.empty() ? L" -> recorded as Typed (MERGED - swallowed prompt " + ShortId(mergedPromptId) + L")" :
                                                                           L" -> recorded as Typed"))) +
                           L"\n";
            }
            else if (msg.event == HookEvent::UserPromptSubmit)
            {
                // Agentmaster (DELIVERY_PLAN.md R3 — instrument, don't guess): an EMPTY-prompt
                // UserPromptSubmit. The live phantom twins (DELIVERY.md §10) were exactly this shape —
                // matched no transcript message, recorded no row — and the ordered machine now keeps
                // them out of the turn accounting (no lastPromptUnixMs stamp, no type-ahead count;
                // HookEvents.h). The scanner's recon-run synth also rides this branch by design.
                upsTrace = L"[ups] " + ShortId(msg.sessionId) + L" chars=0 -> EMPTY (state-only; no stamp, no type-ahead, no record)\n";
            }

            snapshot = s;
            found = true;
            // Only a clean turn-complete advances the Auto Testing (Correctness Rule #1). The
            // ordered machine narrows this further: a Stop consumed by a queued type-ahead
            // prompt stays Running (the next turn is already starting — injecting now would
            // interleave), and a STALE Stop must not re-fire an advance for a turn that
            // already advanced.
            triggerAdvance = ordered.turnComplete;
        }

        if (!upsTrace.empty())
        {
            // DELIVERY_PLAN.md R3 (instrument first): one line per UserPromptSubmit naming its
            // disposition — echo-consumed / recorded / noise / EMPTY — plus size + a folded-text
            // fingerprint, so a phantom/duplicate UPS is self-evident from hooks.log (two deliveries
            // of one message share a hash; the empty twins read chars=0). Logged outside the lock.
            AppendStateLog(L"hooks.log", upsTrace);
        }
        if (!confirmed.line.empty())
        {
            // DELIVERY.md §22: right after its [ups] line, which reads "echo consumed" for both ways to know an echo.
            AppendStateLog(L"hooks.log", confirmed.line);
            if (confirmed.runnerBack)
            {
                AppendStateLog(L"autorunner.log", confirmed.line);
            }
        }
        if (!mergeTrace.empty())
        {
            // R7: the merge verdict goes to BOTH logs (the lost-send precedent) — it is an
            // autorunner-pausing event AND a delivery forensic.
            AppendStateLog(L"hooks.log", mergeTrace);
            AppendStateLog(L"autorunner.log", mergeTrace);
        }
        if (!holdTrace.empty())
        {
            // §14: an autorunner MODE change — both logs, like the [interrupt-hold] that armed it.
            AppendStateLog(L"hooks.log", holdTrace);
            AppendStateLog(L"autorunner.log", holdTrace);
        }
        if (!lineageTrace.empty())
        {
            // The summary's conversation chain: which session a /clear continued (the link the summary's
            // history then lists). Logged outside the lock, like every trace above.
            AppendStateLog(L"hooks.log", lineageTrace);
        }
        if (!branchNoteFrom.empty())
        {
            // SESSION_NOTES.md §5: the branch starts with its origin's note under "a fork of <origin8>". The tab's conversation
            // carry (_BindClaudeSessionToTab) may run before or after this hook: CarryNoteIntoFork writes when the branch has no
            // note yet, and turns that carry's plain copy into the fork's note when it came first - either order ends the same.
            // Outside the lock (file reads and a write). The PC's note belts and the Telegram card follow SessionNotesEpoch().
            try
            {
                if (CarryNoteIntoFork(branchNoteFrom, branchNoteTo, NowMs()))
                {
                    AppendStateLog(L"hooks.log", L"[branch] " + ShortId(branchNoteTo) + L" takes the note of " + ShortId(branchNoteFrom) + L" (\x201C" L"a fork of " +
                                                     ShortId(branchNoteFrom) + L"\x201D on top)\n");
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: the branch keeps whatever note it has (none, or the tab's plain copy); the hook's notify below
                // must still run.
                LogSwallowedException(L"SessionRegistry::OnHookEvent (the branch's note)");
            }
        }
        if (!echoedPromptText.empty())
        {
            // DELIVERY.md §20: the echoed prompt became a message, so its fill is out of the box and can back no
            // placeholder any more — drop it from the paste journal (ForgetPastedText; a no-op for a prompt short
            // enough to have been pasted inline). It must run outside the lock (the forget takes it) and with the
            // body as it was PASTED (PromptFillBody — the sanitized text the verified send journaled).
            try
            {
                ForgetPastedText(msg.sessionId, PromptFillBody(echoedPromptText));
            }
            catch (...)
            {
                // Rule #18. Recovery: the entry stays until the box's next confirmed clear prunes the journal (the
                // pre-§20 lifetime); the hook's notify below must still run.
                LogSwallowedException(L"SessionRegistry::OnHookEvent (forget the echoed fill)");
            }
        }
        if (found)
        {
            _notify(snapshot, msg.event);
        }
        // Agentmaster: fire the bind/adoption handler on EVERY SessionStart — not only when this
        // call CREATED the record — so the app layer can reconcile the tab<->session binding by the
        // STABLE WT_SESSION tabToken. This covers (a) adopting a hand-typed `+`-tab claude (a new,
        // unknown id), AND (b) RE-HOMING a tab whose claude switched conversation id via the
        // in-session `/resume` (the session id changes; the ConPTY / tabToken does not — and the new
        // id may even be a previously-known/archived one, which never created a record here). The
        // reconcile is idempotent: a SessionStart for an already-bound session fast-returns.
        // Agentmaster (OBSERVER.md §21): NOT for a SessionStart with no tabToken — no ConPTY names it, so no window can bind
        // it (the handler only logged "[bind-try] ... token=" and "[adopt] ... observe-only (no tabToken)" in every window).
        // Claude Code's background sessions and the daemon's spares start that way, several per `/fork`; the Fleet Observer
        // places them (a tab that shows the job, or a card of their own).
        if (msg.event == HookEvent::SessionStart && !msg.tabToken.empty())
        {
            // Fan out to every window's bind handler (M9: the registry is a process-wide singleton).
            // Snapshot under the lock, invoke outside it; whichever window hosts this session's tab
            // binds / re-homes it, the rest no-op.
            std::vector<AdoptionHandler> adopters;
            {
                std::lock_guard guard{ _mtx };
                adopters.reserve(_adopters.size());
                for (const auto& a : _adopters)
                {
                    adopters.push_back(a.second);
                }
            }
            for (auto& adopt : adopters)
            {
                if (adopt)
                {
                    try
                    {
                        adopt(msg.sessionId, msg.cwd, msg.tabToken);
                    }
                    catch (...)
                    {
                        // Forensics: the hook-push adoption fan-out. A throw here means a hand-typed
                        // claude never gets bound to its tab (no injector => no Send-now/autorunner).
                        LogSwallowedException(L"SessionRegistry::OnHookEvent adopt");
                    }
                }
            }
        }
        if (triggerAdvance && _advance)
        {
            try
            {
                _advance(msg.sessionId);
            }
            catch (...)
            {
                // Forensics: the turn-complete -> Tests Autorunner advance seam. A throw here stalls
                // the queue for that session with no visible cause (it just never sends the next one).
                LogSwallowedException(L"SessionRegistry::OnHookEvent advance");
            }
        }
        else if (triggerAdvance)
        {
            // Agentmaster (no-silent-inertness): a clean turn-complete landed but NO advance handler
            // is wired — this process runs a registry with no scheduler behind it. Since 2026-10-09
            // that is never the app (Engine.cpp wires SetAdvanceHandler in every build); it is a host
            // that links the engine without SharedEngine() — the test harness, the CLI. Until then it
            // was every release build without Debug Mode / --debug, and that is where this breadcrumb
            // came from: a session that actually HAS queued work sat Pending forever with ZERO
            // per-session trace — the "queued while Running, stuck Pending, never sent" report:
            // queued in a --debug run, the app relaunched without the flag, and every later
            // turn-complete was dropped right here silently. Leave a breadcrumb ONLY when there is
            // Pending/Held work (a session with an empty queue — the normal case — still logs nothing).
            size_t pendingWork = 0;
            for (const auto& p : snapshot.queue)
            {
                if (p.status == PromptStatus::Pending || p.status == PromptStatus::Held)
                {
                    ++pendingWork;
                }
            }
            if (pendingWork > 0)
            {
                AppendStateLog(L"hooks.log",
                               L"[advance-dropped] " + msg.sessionId + L" pending=" + std::to_wstring(pendingWork) +
                                   L" (turn-complete, but no advance handler is wired in this process - the prompt queue runner is not running here, so the queue cannot auto-send)\n");
            }
        }
    }

    void SessionRegistry::ObserveClaude(const ObservedClaude& o)
    {
        if (o.sessionId.empty())
        {
            return; // a correlated-but-never-prompted claude has no conversation id yet (§11d)
        }
        // Agentmaster (RETIRED HOSTS — RetireHostToken; the 2026-08-26 deactivate unbind): an observation
        // of the claude a Deactivate/Restart just CLOSED. Until the hosting window republishes its tab
        // roster (its next ~2.5 s probe), the observer's full survey — every 2 s — still finds that dying
        // process under the OLD shell of the OLD roster entry and reports it for this session with the OLD
        // token. Merging it would put tabToken / pid / presenceStatus of a dead process back on a record
        // that now names the new connection: the liveness sweep then finds no pane holding that token and
        // archives the session, and a stale "busy" heartbeat could keep the scanner reading it as working.
        // Drop the whole observation; log it once per retired token (the survey repeats until the process
        // is gone).
        if (!o.tabToken.empty())
        {
            bool fromRetiredHost = false;
            bool logDrop = false;
            {
                std::lock_guard guard{ _mtx };
                if (const auto* retired = _FindRetiredHostTokenLocked(o.sessionId, o.tabToken, NowMs()))
                {
                    fromRetiredHost = true;
                    logDrop = !retired->observeDropLogged;
                    retired->observeDropLogged = true; // mutable latch, under _mtx
                }
            }
            if (fromRetiredHost)
            {
                if (logDrop)
                {
                    AppendStateLog(L"hooks.log", L"[retired-host] dropped the observation of pid " + std::to_wstring(o.pid) + L" for " + o.sessionId + L" on replaced ConPTY " + o.tabToken + L" (its closing claude, seen through the not-yet-republished roster)\n");
                }
                return;
            }
        }
        SessionInfo snapshot;
        bool created = false;
        bool changed = false;
        std::vector<SessionInfo> superseded; // stale prior conversations of the same claude on this ConPTY (notified outside the lock)
        std::wstring carriedTitleFrom; // OBSERVER.md §21: the conversation whose title a background continuation took (logged outside the lock)
        {
            std::lock_guard guard{ _mtx };
            // Agentmaster (RETIRED HOSTS): the race belt for the pre-check above (a retirement that landed
            // between that check and this lock). Silent — the pre-check logs the ordinary drops.
            if (!o.tabToken.empty() && _FindRetiredHostTokenLocked(o.sessionId, o.tabToken, NowMs()) != nullptr)
            {
                return;
            }
            // Agentmaster (duplicate conversations, OBSERVER.md §20): the belt behind the survey, which never
            // feeds a duplicate tab's claude here. A duplicate's facts (its tab token, pid, heartbeat) would
            // overwrite the host's, so the liveness sweep would look for the session in the wrong tab.
            // Silent: the survey logs each duplicate it finds.
            if (!o.tabToken.empty() && _IsDuplicateConversationHostLocked(o.sessionId, o.tabToken))
            {
                return;
            }
            auto it = _sessions.find(o.sessionId);
            if (it == _sessions.end())
            {
                // First sight of a claude we did NOT Launch (a Manager-Launched one is already
                // registered, so it'd be found). Mirror the hook SessionStart creation: minimal
                // external + live record. ObserveClaude NEVER sets SessionState — leave it Idle
                // (the default); push hooks + the transcript tail own state (Rule #1/#7).
                SessionInfo s;
                s.id = o.sessionId;
                s.workingDir = o.cwd;
                s.state = SessionState::Idle;
                s.external = true;
                s.live = true;
                // Agentmaster (adopt/re-home autorunner default — SetDefaultAutorunnerMode): mirror
                // the hook SessionStart creation above — a first-sight observed claude is a newly-
                // OPENED session, so it gets the cog default MODE (it used to default Off, silently
                // exempting observer-adopted sessions from the Tests Autorunner). Config at CREATION
                // only — enrichment merges below never touch autorunner state, and ObserveClaude
                // still NEVER sets SessionState.
                s.autorunner.mode = _defaultAutorunnerMode;
                // The STATE SETTLE clock (DELIVERY.md §16): the hook-adopt twin — a first-sight session's
                // current status begins now.
                s.stateChangedAtUnixMs = NowMs();
                _order.push_back(o.sessionId);
                it = _sessions.emplace(o.sessionId, Record{ std::move(s) }).first;
                created = true;
            }
            // PRESSURE_POINTS.md §6: every observation writes the record (lastObservedUnixMs at least), so it is taken for
            // writing at once; only the records of RUNNING claudes are observed, a small part of a fleet of dormant tabs.
            auto& s = it->second.Mut();
            const auto prevPid = s.pid; // Agentmaster: the pid we last knew, captured BEFORE the enrichment below overwrites it
            // ObserveClaude never sets SessionState, but it can REVIVE an archived record (live=false ->
            // true, below) — a settle fact, so the clock restarts then (DELIVERY.md §16).
            const auto settleBefore = CaptureSettleFacts(s);

            // Enrichment merge (facts, never state). Track whether anything MEANINGFUL changed so a
            // steady-state re-observe is a no-op (no observer / persist / UI churn each heartbeat).
            const auto assign = [&changed](auto& field, const auto& value) {
                if (field != value)
                {
                    field = value;
                    changed = true;
                }
            };
            if (!o.tabToken.empty())
            {
                assign(s.tabToken, o.tabToken); // the correlation key; never clobber with empty
            }
            assign(s.amSession, o.amSession);
            if (!o.ownerWindowId.empty())
            {
                assign(s.ownerWindowId, o.ownerWindowId); // never clobber a known owner with empty
            }
            assign(s.runningApp, o.runningApp);
            assign(s.pid, o.pid);
            assign(s.liveCwd, o.cwd);
            assign(s.model, o.model);
            assign(s.effort, o.effort);
            if (!o.gitBranch.empty())
            {
                assign(s.branch, o.gitBranch); // Agentmaster: live writer for the git branch (the
                // per-tab overlay's "<workdir folder>/<branch>" row); never clobber a known branch
                // with empty (transcript momentarily unresolved / no branch recorded yet).
            }
            assign(s.permissionMode, o.permissionMode);
            // OBSERVER.md §21: the name the record took from Claude Code LAST time, read before the assign below overwrites it
            // (the detached title rule further down follows Claude Code's renames only while the title still is that name).
            const std::wstring previousBackgroundName = s.sessionName;
            assign(s.background, o.background);
            assign(s.sessionName, o.sessionName);
            // Agentmaster (OBSERVER.md §21 — Claude Code BACKGROUND SESSIONS): the job the conversation runs in (as observed:
            // "" once it runs in an ordinary claude again), whether no tab of ours shows it, and the conversation it was made
            // from — a parent never changes, so an observation that does not know it (a tab whose claude runs the conversation
            // itself) never erases it.
            assign(s.bgJobId, o.bgJobId);
            assign(s.bgDetached, o.bgDetached);
            if (!o.bgParentId.empty())
            {
                assign(s.bgParentId, o.bgParentId);
            }
            if (o.bgDetached)
            {
                // No tab of ours shows this job: a token left on the record names a tab that closed (an attach tab, the tab a
                // `/fork` parked the conversation from) — the Telegram bot would read it as "in a tab", the reconcile would
                // try to bind to it. The token comes back with the next tab that shows the job.
                if (!s.tabToken.empty())
                {
                    s.tabToken.clear();
                    changed = true;
                }
                // The card's title is Claude Code's own name for the session, followed across its renames until somebody
                // gives the record another title (FollowBackgroundSessionName). A GUID is never a title (the old cards).
                const std::wstring followed = FollowBackgroundSessionName(s.title, previousBackgroundName, o.sessionName);
                if (followed != s.title)
                {
                    s.title = followed;
                    changed = true;
                }
            }
            if (!o.carryTitleFrom.empty() && s.title.empty())
            {
                // A tab now shows the background continuation of the conversation it was bound to (a `/fork` or `/bg` park, an
                // attach after a restart): the tab keeps its name. Set here, under the same lock that stamps the tab's token,
                // so the reconcile's re-home finds the title already in place and pins it instead of a folder name.
                if (const auto from = _sessions.find(o.carryTitleFrom); from != _sessions.end() && !from->second.Info().title.empty())
                {
                    s.title = from->second.Info().title;
                    changed = true;
                    carriedTitleFrom = from->first;
                }
            }
            // Presence heartbeat (busy/idle/waiting/shell) — a display FACT, never SessionState
            // (Rule #13). A flip notifies (turn-cadence, not per-survey noise) so a hook-less
            // session's status chip updates live.
            assign(s.presenceStatus, o.presenceStatus);
            // The "waiting" detail rides the same flip. Deliberately assigned UNCONDITIONALLY
            // (assign writes empties): it must CLEAR the moment claude leaves "waiting", or a
            // stale "input needed" would outlive the question it described.
            assign(s.presenceWaitingFor, o.presenceWaitingFor);
            // Agentmaster: do NOT bounce a session we INTENTIONALLY archived back to live while
            // its claude.exe is still winding down. A tab-close / window-teardown archive flips live=false,
            // but the process lingers (and may still sit in a window's published roster) for up to ~1
            // survey, so the very next ObserveClaude would correlate the DYING process and revive a
            // phantom live card until it finally exits. The lingering process keeps its pid, so revive
            // only on a genuinely DIFFERENT pid (a real re-run of this conversation) — never the same
            // (dying) one. Facts are still enriched above either way; the no-tab archive branch
            // (_ArchiveClaudeSession) additionally ProcessAlive-guards. (A first-sight external claude is
            // created live in the branch above — this gate only governs reviving an EXISTING !live record.)
            if (!s.live)
            {
                if (o.pid != 0 && o.pid != prevPid)
                {
                    s.live = true; // an observed claude on a NEW pid is genuinely running (Rule #7)
                    changed = true;
                }
            }
            StampSettleClock(s, settleBefore, NowMs()); // a revival above restarts the settle clock; nothing else here moves a settle fact
            if (s.workingDir.empty() && !o.cwd.empty())
            {
                s.workingDir = o.cwd; // the persisted M-axis; liveCwd alone tracks a live `cd`
                changed = true;
            }
            // Provenance timestamp: always refreshed, but it alone is NOT a "change" (it must not
            // trigger the observer/persist cascade every heartbeat).
            s.lastObservedUnixMs = o.observedUnixMs;
            // Transcript timing (conversation age + last activity). Refreshed silently like
            // lastObservedUnixMs — NOT a "change" (mtime ticks on every write; the Manager computes
            // the "ago" live from these each refresh, so they need not drive the cascade). Never
            // clobber a known value with 0 (transcript momentarily unresolved).
            if (o.createdUnixMs != 0)
            {
                s.convCreatedUnixMs = o.createdUnixMs;
            }
            if (o.lastActivityUnixMs != 0)
            {
                s.convLastActivityUnixMs = o.lastActivityUnixMs;
            }
            if (o.apiActivityUnixMs != 0)
            {
                // The ⚡ half (ServerCacheStillWarm): the PARENT conversation's own last line — no
                // subagent/teammate side-file fold, no mtime fallback (see convApiActivityUnixMs).
                s.convApiActivityUnixMs = o.apiActivityUnixMs;
            }
            // Agentmaster (MOST RECENT sort): the transcript-tail TURN BOUNDARIES — the PULL half of the
            // turnStart/turnEnd stamps (OnHookEvent is the push half, NoteExternalPrompt the pull-echo).
            // Monotonic MAX, never a plain assign: a hook's wire ts can be newer than the last tail read
            // (the survey lags ~2s), and a tail window that missed the prompt line reads 0 — neither may
            // regress the other. Silent like the rest of the transcript timing (not a "change" — no
            // observer/persist cascade per survey): the order is re-read at the next rebuild, and the
            // value rides the next real change into sessions.json (a Stop / archive always follows).
            if (o.turnStartUnixMs > s.turnStartUnixMs)
            {
                s.turnStartUnixMs = o.turnStartUnixMs;
            }
            if (o.turnEndUnixMs > s.turnEndUnixMs)
            {
                s.turnEndUnixMs = o.turnEndUnixMs;
            }

            // One ConPTY = one live conversation (Rule #14 / session-id divergence): this observed claude
            // (pid o.pid) is the CURRENT conversation on its tabToken, resolved from claude's own pid-keyed
            // presence heartbeat. Archive any STALE prior conversation of the SAME process still flagged
            // live on that ConPTY, so the tab reconciler binds exactly one session (the newest) instead of
            // churning between divergent ids and flickering the tab title. Only a live winner supersedes;
            // pid + freshness guards protect a sibling sub-claude / the genuinely-current conversation.
            if (s.live && !s.tabToken.empty())
            {
                superseded = _SupersedeStaleTabSiblings(o.sessionId, s.tabToken, s.pid, TabSessionFreshness(s));
            }

            changed = changed || created;
            snapshot = s;
        }

        if (!carriedTitleFrom.empty())
        {
            AppendStateLog(L"hooks.log", L"[bg] " + ShortId(o.sessionId) + L" (Claude Code background job " + o.bgJobId + L") continues " + ShortId(carriedTitleFrom) +
                                             L" in its tab and keeps that tab's title \x201C" + snapshot.title + L"\x201D\n");
        }
        if (created && !o.tabToken.empty())
        {
            // Fire the bind/adoption handlers (outside the lock) so the app correlates the tabToken
            // (WT_SESSION) to its ConPTY and binds an injector — the same promotion path as a hook
            // SessionStart. Fan out to every window (M9); whichever hosts this tab binds it, the rest
            // no-op. Only on creation: a steady-state re-observe must not re-fire adoption.
            // Agentmaster (OBSERVER.md §21): and only with a tabToken — a DETACHED background session (no tab of ours shows
            // it) has no ConPTY any window could bind; its card is its own.
            std::vector<AdoptionHandler> adopters;
            {
                std::lock_guard guard{ _mtx };
                adopters.reserve(_adopters.size());
                for (const auto& a : _adopters)
                {
                    adopters.push_back(a.second);
                }
            }
            for (auto& adopt : adopters)
            {
                if (adopt)
                {
                    try
                    {
                        adopt(o.sessionId, o.cwd, o.tabToken);
                    }
                    catch (...)
                    {
                        // Forensics: the PULL (Fleet Observer) adoption fan-out — the always-correct
                        // floor beneath the lossy hook push. A throw here is the no-hooks claude's
                        // LAST chance to be bound, so losing it silently loses the session entirely.
                        LogSwallowedException(L"SessionRegistry::ObserveClaude adopt");
                    }
                }
            }
        }
        if (changed)
        {
            _notify(snapshot, HookEvent::Unknown);
        }
        // Each stale sibling archived above (live=false): notify so its hosting window drops the live
        // card / hides the tab-strip dot and persistence saves it as Archived (restorable). Outside the
        // lock, like every other _notify.
        for (const auto& gone : superseded)
        {
            _notify(gone, HookEvent::Unknown);
        }
    }

    // Agentmaster (OBSERVER.md §21): see the declaration.
    bool SessionRegistry::RetireBackgroundSpare(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return false;
        }
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(sessionId);
            if (it == _sessions.end())
            {
                return false; // the hook never made one (or it is gone already)
            }
            const auto& s = it->second.Info();
            // Exactly the record a spare's token-less SessionStart minted, or nothing: anything a tab, a rename or a queued
            // prompt added makes it somebody's session, and Rule #16 forbids dropping one of those.
            if (!s.external || _injectors.find(sessionId) != _injectors.end() || !s.queue.empty() || !s.title.empty())
            {
                return false;
            }
        }
        // Removed outside the check's lock (Remove takes it again and notifies outside it). Nothing can bind the record in
        // between: it has no tabToken and no tab of ours shows a spare.
        Remove(sessionId);
        AppendStateLog(L"hooks.log", L"[bg-spare] " + ShortId(sessionId) + L" forgotten: a Claude Code daemon SPARE (a background process parked until a job needs it) - its id is a placeholder that never gets a conversation, so it gets no card\n");
        return true;
    }

    // Agentmaster (OBSERVER.md §21): see the declaration.
    std::vector<std::wstring> SessionRegistry::TablessLiveSessionIds() const
    {
        std::lock_guard guard{ _mtx };
        std::vector<std::wstring> out;
        for (const auto& id : _order)
        {
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                continue;
            }
            const auto& s = it->second.Info();
            // No tab of ours: no ConPTY token and no injector (every launch, restore, bind and dormant park sets both). Claude
            // only: a Codex record is managed with its tab's token, and nothing else mints a token-less one.
            if (s.live && s.kind == AgentKind::Claude && s.tabToken.empty() && _injectors.find(id) == _injectors.end())
            {
                out.push_back(id);
            }
        }
        return out;
    }

    // Agentmaster (OBSERVER.md §21): see the declaration.
    bool SessionRegistry::RetireTablessSession(const std::wstring& sessionId, bool hasTranscript, int64_t nowMs)
    {
        if (sessionId.empty())
        {
            return false;
        }
        bool removeIt = false;
        SessionInfo snapshot;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(sessionId);
            if (it == _sessions.end())
            {
                return false;
            }
            const SessionInfo& s = it->second.Info(); // read-only until the archive below (PRESSURE_POINTS.md §6: Mut() only to write)
            // Re-checked under the lock: a tab may have bound it since the candidate list was read.
            if (!s.live || s.kind != AgentKind::Claude || !s.tabToken.empty() || _injectors.find(sessionId) != _injectors.end())
            {
                return false;
            }
            // The grace: a hook or an observation within it means a claude still speaks for the record (a fresh one whose
            // presence row is not written yet, a job between surveys). A record never heard from at all is quiet by definition.
            const int64_t lastHeard = (std::max)(s.lastHookUnixMs, s.lastObservedUnixMs);
            if (lastHeard != 0 && nowMs - lastHeard < kTablessRetireGraceMs)
            {
                return false;
            }
            // A record that never got a conversation is a placeholder (a spare that exited before a survey named it a spare):
            // forgotten. Anything with a transcript or a queue is a real session: archived, never dropped (Rule #16).
            removeIt = !hasTranscript && s.external && s.queue.empty();
            if (!removeIt)
            {
                SessionInfo& w = it->second.Mut(); // the archive writes: the cached lean copies go
                const auto settleBefore = CaptureSettleFacts(w);
                w.live = false;
                w.bgDetached = false;
                StampSettleClock(w, settleBefore, NowMs()); // archiving flips a settle fact (DELIVERY.md §16)
                snapshot = w;
            }
        }
        if (removeIt)
        {
            Remove(sessionId); // notifies like every removal
            AppendStateLog(L"hooks.log", L"[tabless] " + ShortId(sessionId) + L" forgotten: no tab of ours showed it, no live claude runs it any more, and it never got a conversation (no transcript) - a placeholder, so its card goes\n");
            return true;
        }
        AppendStateLog(L"hooks.log", L"[tabless] " + ShortId(sessionId) + L" (\"" + snapshot.title + L"\") archived: no tab of ours showed it and no live claude runs it any more (a background job that ended) - resumable from the Sessions browser\n");
        _notify(snapshot, HookEvent::Unknown);
        return true;
    }

    // Agentmaster (RETIRED HOSTS): see the declaration. Pruning happens here, on the write path, so the read
    // path (_FindRetiredHostTokenLocked, hit by every hook and every observation) never allocates.
    void SessionRegistry::RetireHostToken(const std::wstring& sessionId, const std::wstring& tabToken)
    {
        if (sessionId.empty() || tabToken.empty())
        {
            return; // nothing names a host — nothing to retire
        }
        const int64_t now = NowMs();
        {
            std::lock_guard guard{ _mtx };
            auto& retired = _retiredHostTokens[sessionId];
            // Drop the expired entries, and any earlier entry for this same token: re-retiring a token (a
            // second park of an already-parked host is refused upstream, but a restart racing a park is
            // not) refreshes its clock instead of stacking a duplicate.
            retired.erase(std::remove_if(retired.begin(), retired.end(), [&](const RetiredHostToken& r) {
                              return now - r.retiredAtUnixMs >= kRetiredHostTokenTtlMs || TabTokenEq(r.token, tabToken);
                          }),
                          retired.end());
            retired.push_back(RetiredHostToken{ tabToken, now, false });
            // Bound the list: the oldest retirement goes first (its dying process is the longest gone).
            while (retired.size() > kRetiredHostTokensPerSession)
            {
                retired.erase(retired.begin());
            }
        }
        AppendStateLog(L"hooks.log", L"[retired-host] " + sessionId + L" no longer hosted by ConPTY " + tabToken + L" \x2014 its closing claude's observations and hooks are ignored for " + std::to_wstring(kRetiredHostTokenTtlMs / 60000) + L" min\n");
    }

    bool SessionRegistry::IsRetiredHostToken(const std::wstring& sessionId, const std::wstring& tabToken) const
    {
        std::lock_guard guard{ _mtx };
        return _FindRetiredHostTokenLocked(sessionId, tabToken, NowMs()) != nullptr;
    }

    // Agentmaster (RETIRED HOSTS): see the declaration. A linear scan of at most
    // kRetiredHostTokensPerSession entries for the one session — the per-hook cost is a map miss for every
    // session that was never parked or restarted.
    const SessionRegistry::RetiredHostToken* SessionRegistry::_FindRetiredHostTokenLocked(const std::wstring& sessionId, const std::wstring& tabToken, int64_t nowUnixMs) const noexcept
    {
        if (tabToken.empty())
        {
            return nullptr; // a token-less hook / observation names no host, so no retirement can apply
        }
        const auto it = _retiredHostTokens.find(sessionId);
        if (it == _retiredHostTokens.end())
        {
            return nullptr;
        }
        for (const auto& r : it->second)
        {
            if (nowUnixMs - r.retiredAtUnixMs < kRetiredHostTokenTtlMs && TabTokenEq(r.token, tabToken))
            {
                return &r;
            }
        }
        return nullptr; // expired entries are ignored here and pruned on the next RetireHostToken
    }

    // Agentmaster (duplicate conversations, OBSERVER.md §20): see the declaration. The set is REPLACED, not
    // merged — the survey sees every tab each time, so a tab whose copy exited (or that became the host)
    // simply drops out. The drop-log latches are pruned to the pairs that stay duplicates, so a pair that
    // returns later logs its first drop again.
    void SessionRegistry::SetDuplicateConversationHosts(const std::vector<DuplicateConversation>& duplicates)
    {
        std::unordered_map<std::wstring, std::vector<std::wstring>> next;
        for (const auto& d : duplicates)
        {
            if (d.sessionId.empty())
            {
                continue; // nothing names a conversation
            }
            std::vector<std::wstring> wts;
            for (const auto& wt : d.duplicateWts)
            {
                // Never list the host itself: its hooks are the ones the record must follow.
                if (!wt.empty() && !TabTokenEq(wt, d.hostWt))
                {
                    wts.push_back(wt);
                }
            }
            if (!wts.empty())
            {
                next.emplace(d.sessionId, std::move(wts));
            }
        }
        std::lock_guard guard{ _mtx };
        _duplicateHosts.swap(next);
        // Keep a latch only while its pair is still a duplicate. The key is "<session id>|<lowercase token>"
        // (OnHookEvent writes it); the session id half is compared as given.
        for (auto it = _duplicateHostDropLogged.begin(); it != _duplicateHostDropLogged.end();)
        {
            const auto bar = it->first.find(L'|');
            const bool keep = bar != std::wstring::npos && _IsDuplicateConversationHostLocked(it->first.substr(0, bar), it->first.substr(bar + 1));
            it = keep ? std::next(it) : _duplicateHostDropLogged.erase(it);
        }
    }

    bool SessionRegistry::IsDuplicateConversationHost(const std::wstring& sessionId, const std::wstring& tabToken) const
    {
        std::lock_guard guard{ _mtx };
        return _IsDuplicateConversationHostLocked(sessionId, tabToken);
    }

    // Agentmaster (duplicate conversations): see the declaration. A map miss for every session that runs in
    // one tab — the normal case — so the per-hook cost stays one hash lookup.
    bool SessionRegistry::_IsDuplicateConversationHostLocked(const std::wstring& sessionId, const std::wstring& tabToken) const noexcept
    {
        if (tabToken.empty() || _duplicateHosts.empty())
        {
            return false;
        }
        // The session ids in the set are the survey's (presence heartbeat, lowercase GUIDs); a hook's id
        // comes from the same payload field, so an exact find is the right match.
        const auto it = _duplicateHosts.find(sessionId);
        if (it == _duplicateHosts.end())
        {
            return false;
        }
        for (const auto& wt : it->second)
        {
            if (TabTokenEq(wt, tabToken))
            {
                return true;
            }
        }
        return false;
    }

    bool SessionRegistry::Update(const std::wstring& id, const std::function<void(SessionInfo&)>& mutate)
    {
        SessionInfo snapshot;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                return false;
            }
            // Agentmaster (the STATE SETTLE hold — DELIVERY.md §16): the generic mutator is where every
            // UI triage move (Move to Waiting-for-you / Idle / Done), the scanner's Waiting -> Idle decay,
            // an archive, the Codex reconcile AND every queue insertion land — so the registry stamps the
            // settle clocks here, after the opaque mutate, instead of trusting each caller to remember.
            // PRESSURE_POINTS.md §6: the mutator may write anything, so the record is taken for writing (its cached lean
            // copies go) before it runs — a mutator that changes nothing costs one extra copy at the next per-pass read.
            SessionInfo& rec = it->second.Mut();
            const auto settleBefore = CaptureSettleFacts(rec);
            mutate(rec);
            ApplyPinHold(rec); // MESSAGING.md §5.3: a pinned live session never lands in Idle
            const int64_t settleNow = NowMs();
            StampSettleClock(rec, settleBefore, settleNow);
            StampNewlyQueuedPrompts(rec.queue, settleNow);
            snapshot = rec;
        }
        _notify(snapshot, HookEvent::Unknown);
        return true;
    }

    void SessionRegistry::UpdateQuiet(const std::wstring& id, const std::function<void(SessionInfo&)>& mutate)
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return;
        }
        // Same settle bookkeeping as Update (DELIVERY.md §16) — today's quiet callers touch no settle fact
        // and queue nothing, so this is a cheap no-op, but a quiet path that ever did must not slip past
        // the hold. Stamping a field is not a notify, so the quiet contract below is unchanged.
        // PRESSURE_POINTS.md §6: quiet for the observers, but a write all the same — the cached lean copies go.
        SessionInfo& rec = it->second.Mut();
        const auto settleBefore = CaptureSettleFacts(rec);
        mutate(rec);
        const int64_t settleNow = NowMs();
        StampSettleClock(rec, settleBefore, settleNow);
        StampNewlyQueuedPrompts(rec.queue, settleNow);
        // Deliberately NO _notify: this path exists precisely to avoid the persist / UI / advance
        // cascade for transient, high-frequency fields (e.g. streamed assistant text).
    }

    void SessionRegistry::SetStarted(const std::wstring& id, bool started)
    {
        SessionInfo snapshot;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || it->second.Info().started == started)
            {
                return; // unknown id, or no change -> no observer churn on the re-assert tick
            }
            // A dormant tab whose claude just launched (or a tab just parked by Deactivate) changed a
            // settle fact: restart the settle clock (DELIVERY.md §16), so a freshly activated session's
            // startup churn settles before its queue moves.
            SessionInfo& rec = it->second.Mut();
            const auto settleBefore = CaptureSettleFacts(rec);
            rec.started = started;
            // Agentmaster (PERSISTENCE.md §14 "A busy session no run started"): its claude came back, so the mark that kept "busy
            // when Agentmaster went down" for the next app start is spent — the restart's cut is the new claude's now, and its own
            // state says what the next start finds. The _notify below marks the record for the fleet store, so the saved mark goes
            // with this same change. Only a START clears it: a park (started -> false) neither sets nor keeps one.
            if (started)
            {
                rec.busyAtAppRestart = false;
            }
            StampSettleClock(rec, settleBefore, NowMs());
            snapshot = rec;
        }
        _notify(snapshot, HookEvent::Unknown);
    }

    // Agentmaster (PENDING_INPUT.md): record the UNSENT input-box draft. The field is always updated
    // (change-gated), but a _notify fires ONLY on the BOOLEAN hasPending FLIP — empty<->non-empty —
    // which is exactly "the observer can reliably say 'yes pending' then 'no pending'". This matches the
    // presence heartbeat's "notify on a flip, not per-survey" cadence: a draft moves as the user types,
    // so a per-keystroke notify would needlessly run the persist / board-rebuild / scheduler cascade,
    // but the appear/clear TRANSITIONS are infrequent (turn-cadence) and are what the tab-strip + board
    // animations key on. A text-only edit (still non-empty) updates the field QUIETLY. Returns true iff
    // the boolean flipped (== whether it notified), so the caller logs/acts exactly on a transition.
    // The UI-lane caller (TerminalPage::_PendingScanStarted) debounces the CLEAR so a single mis-read of a
    // mid-repaint frame can't produce a spurious flip. No-op for an unknown id. Thread-safe; notify is
    // raised OUTSIDE the lock (observers may re-enter), like every other _notify.
    bool SessionRegistry::SetPendingInput(const std::wstring& id, const std::wstring& text)
    {
        SessionInfo snapshot;
        bool flipped = false;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                return false; // unknown id
            }
            if (it->second.Info().pendingInput == text)
            {
                // No text change — but a non-empty re-observation still REFRESHES the observation
                // stamp (quietly): "now - pendingInputUnixMs stays within a few ticks" is exactly how
                // consumers tell a LIVE draft from a carried MEMORY (a restored/dormant session whose
                // stamp froze at the last real read). PENDING_INPUT.md §5.
                // PRESSURE_POINTS.md §6: a write, so through Mut() — only tabs holding a draft get here.
                if (!text.empty())
                {
                    it->second.Mut().pendingInputUnixMs = NowMs();
                }
                return false;
            }
            SessionInfo& rec = it->second.Mut();
            const bool wasPending = !rec.pendingInput.empty();
            const bool nowPending = !text.empty();
            rec.pendingInput = text;
            rec.pendingInputUnixMs = nowPending ? NowMs() : 0;
            if (!nowPending)
            {
                rec.pendingPasteRefs.clear(); // the draft is gone — its paste annotation goes with it
            }
            flipped = (wasPending != nowPending);
            if (flipped)
            {
                snapshot = rec; // capture for the notify; a text-only edit skips this (stays quiet)
            }
        }
        if (flipped)
        {
            _notify(snapshot, HookEvent::Unknown); // marks the record for the fleet store too
        }
        else
        {
            // Agentmaster (SESSIONS_STORE.md §4.3): a text-only edit stays quiet for the observers, but the draft's TEXT is
            // persisted (a restart types it back): the fleet store must save it. The stamp-only refresh above marks nothing
            // on purpose: it changes at every draft scan, and the store's sweep saves it at most once a minute.
            _markChanged(id);
        }
        return flipped;
    }

    // Agentmaster (PENDING_INPUT.md §2b): record the paste-cache resolver's verdict for the current
    // draft. QUIET by design (no _notify): the annotation is display-only and always rides a draft the
    // flip notify already announced; resolving happens off-thread AFTER the draft was committed, so a
    // notify here would just re-run the persist/board cascade for a tooltip line. Change-gated. No-op
    // for an unknown id or a session whose draft has meanwhile cleared (a late resolve must not
    // resurrect an annotation for a sent message).
    void SessionRegistry::SetPendingPasteRefs(const std::wstring& id, const std::wstring& refs)
    {
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || it->second.Info().pendingInput.empty() || it->second.Info().pendingPasteRefs == refs)
            {
                return;
            }
            it->second.Mut().pendingPasteRefs = refs;
        }
        // Agentmaster (SESSIONS_STORE.md §4.3): the paste references are persisted with the draft (they rebind its
        // placeholders after a restart): the fleet store saves them. Outside the lock, as the sink requires.
        _markChanged(id);
    }

    // Agentmaster (PENDING_INPUT.md §2c — the PASTE JOURNAL): see the header. The caps are enforced in a
    // fixed order so every exit leaves the per-session AND the fleet-wide invariants true: normalize +
    // filter (inline pastes never back a placeholder; a giant one is refused outright), de-dupe the newest
    // entry, append, trim this session (count, then chars), then evict fleet-wide oldest-first. Quiet —
    // a journal is resolver input, not observable state, so nothing notifies.
    void SessionRegistry::NotePastedText(const std::wstring& id, const std::wstring& rawText, int64_t unixMs)
    {
        std::wstring text = NormalizePastedTextLikeClaude(rawText);
        if (text.empty() || text.size() > kPasteJournalMaxEntryChars || !ClaudeWouldCollapsePaste(text))
        {
            return; // nothing claude could render as a placeholder, or too big to hold on to
        }
        const int64_t stamp = unixMs != 0 ? unixMs : NowMs();
        std::lock_guard guard{ _mtx };
        if (_sessions.find(id) == _sessions.end())
        {
            return; // an unknown session — its pastes would be unreachable (and never pruned)
        }
        auto& journal = _pasteJournals[id];
        if (!journal.empty() && journal.back().text == text)
        {
            journal.back().unixMs = stamp; // an identical re-paste: one entry, refreshed (resolution is content-equal either way)
            return;
        }
        _pasteJournalChars += text.size();
        journal.push_back(PasteJournalEntry{ std::move(text), stamp });
        // This session's caps — oldest first (placeholders resolve against the NEWEST same-length pastes).
        size_t sessionChars = 0;
        for (const auto& e : journal)
        {
            sessionChars += e.text.size();
        }
        while (journal.size() > 1 && (journal.size() > kPasteJournalMaxEntriesPerSession || sessionChars > kPasteJournalMaxSessionChars))
        {
            sessionChars -= journal.front().text.size();
            _pasteJournalChars -= (std::min)(_pasteJournalChars, journal.front().text.size());
            journal.erase(journal.begin());
        }
        // The fleet-wide cap: evict the globally OLDEST entry (each journal is time-ordered, so the
        // candidates are the fronts) until under — but never the entry just recorded.
        while (_pasteJournalChars > kPasteJournalMaxTotalChars)
        {
            std::vector<PasteJournalEntry>* oldest = nullptr;
            for (auto& [sid, entries] : _pasteJournals)
            {
                const bool isNewest = (&entries == &journal) && entries.size() == 1;
                if (!entries.empty() && !isNewest && (!oldest || entries.front().unixMs < oldest->front().unixMs))
                {
                    oldest = &entries;
                }
            }
            if (!oldest)
            {
                break; // only the just-recorded entry remains — it alone is under the per-entry cap
            }
            _pasteJournalChars -= (std::min)(_pasteJournalChars, oldest->front().text.size());
            oldest->erase(oldest->begin());
        }
    }

    std::vector<PasteJournalEntry> SessionRegistry::PasteJournal(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _pasteJournals.find(id);
        return it != _pasteJournals.end() ? it->second : std::vector<PasteJournalEntry>{};
    }

    void SessionRegistry::ClearPasteJournal(const std::wstring& id)
    {
        std::lock_guard guard{ _mtx };
        const auto it = _pasteJournals.find(id);
        if (it == _pasteJournals.end())
        {
            return;
        }
        for (const auto& e : it->second)
        {
            _pasteJournalChars -= (std::min)(_pasteJournalChars, e.text.size());
        }
        _pasteJournals.erase(it);
    }

    // Agentmaster (DELIVERY.md §20): see the header. The normalization runs BEFORE the lock (NotePastedText's
    // recipe: the copy of a multi-KB text never extends the registry's critical section), and only the
    // NEWEST equal entry goes — the one the send itself refreshed or appended last, since NotePastedText folds
    // an identical re-paste into the newest entry.
    void SessionRegistry::ForgetPastedText(const std::wstring& id, const std::wstring& rawText)
    {
        const std::wstring text = NormalizePastedTextLikeClaude(rawText);
        if (text.empty() || !ClaudeWouldCollapsePaste(text))
        {
            return; // NotePastedText never recorded such a text: nothing to look for (and no lock to take)
        }
        std::lock_guard guard{ _mtx };
        const auto it = _pasteJournals.find(id);
        if (it == _pasteJournals.end())
        {
            return;
        }
        auto& journal = it->second;
        for (size_t i = journal.size(); i-- > 0;)
        {
            if (journal[i].text == text)
            {
                _pasteJournalChars -= (std::min)(_pasteJournalChars, journal[i].text.size());
                journal.erase(journal.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
        if (journal.empty())
        {
            _pasteJournals.erase(it); // an empty journal is no journal (PasteJournal answers {} either way)
        }
    }

    void SessionRegistry::MovePasteJournal(const std::wstring& fromId, const std::wstring& toId)
    {
        if (fromId == toId)
        {
            return;
        }
        std::lock_guard guard{ _mtx };
        const auto it = _pasteJournals.find(fromId);
        if (it == _pasteJournals.end())
        {
            return;
        }
        auto moved = std::move(it->second);
        _pasteJournals.erase(it);
        auto& target = _pasteJournals[toId];
        for (auto& e : moved)
        {
            target.push_back(std::move(e)); // the fleet total is unchanged — the chars only changed owner
        }
        // Re-apply the per-session count cap on the merged journal (chars follow the same entries).
        while (target.size() > kPasteJournalMaxEntriesPerSession)
        {
            _pasteJournalChars -= (std::min)(_pasteJournalChars, target.front().text.size());
            target.erase(target.begin());
        }
    }

    // Agentmaster (DELIVERY_PLAN.md R5 — the tri-state box read): record the box's observed STATE.
    // Change-gated + QUIET, except the BLOCKED→UNBLOCKED release (NoBox/MenuOpen → anything else),
    // which notifies — that release is what re-fires an advance DecideAdvance held on the box (the
    // delivery gate's close-notify idiom; entering the blocked set needs no notify, holds happen at
    // decide time). The change stamp anchors the scanner's ShouldWarnOnBoxNotVisible warning
    // (and is RE-STAMPED by an explicit autorunner re-arm - DELIVERY.md §12).
    void SessionRegistry::SetPendingBoxState(const std::wstring& id, InputBoxState state)
    {
        SessionInfo snapshot;
        bool release = false;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || it->second.Info().pendingBoxState == state)
            {
                return;
            }
            const auto blocked = [](InputBoxState v) noexcept {
                return v == InputBoxState::NoBox || v == InputBoxState::MenuOpen;
            };
            SessionInfo& rec = it->second.Mut(); // a real change (gated above): the cached lean copies go
            release = blocked(rec.pendingBoxState) && !blocked(state);
            rec.pendingBoxState = state;
            rec.pendingBoxStateUnixMs = NowMs();
            if (release)
            {
                snapshot = rec;
            }
        }
        if (release)
        {
            _notify(snapshot, HookEvent::Unknown);
        }
    }

    void SessionRegistry::NoteExternalPrompt(const std::wstring& id, const std::wstring& text, int64_t observedUnixMs)
    {
        if (text.empty())
        {
            return;
        }
        SessionInfo snapshot;
        bool changed = false;
        std::wstring pullEchoTrace; // DELIVERY_PLAN.md R1: filled under the lock, logged after it
        std::wstring mergeTrace; // DELIVERY_PLAN.md R7: the pull-side [merge-detected] line
        std::wstring holdTrace; // DELIVERY.md §14: the pull-side [interrupt-resume] line
        std::wstring echoedPromptText; // DELIVERY.md §20: the prompt this line vouched for — its fill leaves the paste journal after the lock
        DeliveryConfirmation confirmed; // DELIVERY.md §22: the prompt the second look found behind this line; its log line is written after the lock
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                return;
            }
            // PRESSURE_POINTS.md §6: a real human prompt line, read once by the scanner — it stamps and records, so the record
            // is taken for writing (its cached lean copies go).
            auto& s = it->second.Mut();
            // Agentmaster (MOST RECENT sort): a REAL human prompt line (the scanner calls this only for
            // non-noise UserPrompt events) is a turn START — stamp it with the line's own timestamp, the
            // pull twin of OnHookEvent's UserPromptSubmit stamp that a hookless/adopted session never
            // gets, and instant where the observer's tail read lags a survey. Monotonic; bookkeeping-
            // QUIET like the echo consume below (the Typed record / the scanner's state synth notify).
            if (observedUnixMs > s.turnStartUnixMs)
            {
                s.turnStartUnixMs = observedUnixMs;
            }
            // Idempotent: a message already recorded (status Sent — a Typed capture or an injected
            // Flight prompt's echo, which also shows up as a user line in the transcript) must not
            // be duplicated. Pending plan items are NOT "recorded messages", so they don't suppress
            // recording a human message that happens to match a queued prompt's text. Newline-fold
            // both sides (DELIVERY.md RC6) — the transcript text carries \n while a compose-queued
            // prompt's record may carry \r, the same mismatch the echo consume folds for.
            //
            // Agentmaster (DELIVERY_PLAN.md R1 — the PULL echo-consume): a fold-matched Sent+unechoed
            // Autorun prompt is not merely deduped — this transcript user line IS the proof our
            // injection became a message, so mark it `echoed`. That unifies delivery evidence across
            // hooked AND no-hook sessions ("echoed" = it became a message, fed by the push hook OR by
            // this), which is what the pickup guard, the Enter-retry watchdog, and the lost-send
            // verdict (DecideLostSend) all key on. UNLIKE the push consume, there is deliberately NO
            // recency window on the consume: the line's OWN timestamp (observedUnixMs, when the caller
            // has one) is the staleness filter — a replayed OLD identical line (ts before the send)
            // must not vouch for a NEW send, but a scanner that reads the line late (write-lag, a
            // catch-up pass) must still consume it, or the lost-send verdict would fire on a
            // demonstrably-delivered prompt. observedUnixMs==0 (no per-line ts) trusts the match.
            //
            // DELIVERY.md §15: the compare is the full compare KEY (NormalizePromptTextForCompare —
            // the RC6 newline fold plus invisible characters dropped plus NFC). The transcript line
            // is claude's cleaned, NFC submit while an Autorun p.text is our raw queued text, and a
            // push-recorded Typed row is claude's text again — so the key is what lets the pull-echo
            // vouch for a sanitized delivery AND lets a Hebrew prompt's pull twin dedupe against its
            // push row instead of recording it twice.
            const std::wstring textFolded = NormalizePromptTextForCompare(text);
            bool alreadyRecorded = false;
            for (auto& p : s.queue)
            {
                if (p.status != PromptStatus::Sent || NormalizePromptTextForCompare(p.text) != textFolded)
                {
                    continue;
                }
                alreadyRecorded = true;
                if (p.origin == PromptOrigin::Autorun && !p.echoed &&
                    (observedUnixMs == 0 || p.sentAtUnixMs == 0 || observedUnixMs >= p.sentAtUnixMs))
                {
                    p.echoed = true; // the transcript confirmed the send became a message (pull evidence)
                    pullEchoTrace = L"[pull-echo] " + ShortId(id) + L" prompt " + ShortId(p.id) +
                                    L" (transcript confirmed the delivered prompt became a message)\n";
                    echoedPromptText = p.text; // §20: copied, not referenced — the queue may change once the lock is gone
                    break; // consume at most one — mirrors the push consume's one-echo-per-injection rule
                }
            }
            // DELIVERY.md §22 — the SECOND LOOK's pull twin (OnHookEvent has the why): the line matches no Sent row's
            // words, but a delivered prompt can still be behind it. It also reaches a prompt a verdict has called lost: the
            // scan above skips every row that is not Sent. The caller never passes protocol traffic, which this look must
            // not judge; a line without its own time (observedUnixMs == 0) proves nothing and is recorded as before.
            if (!alreadyRecorded)
            {
                if (QueuedPrompt* const p = PromptBehindMessage(s.queue, text, observedUnixMs))
                {
                    alreadyRecorded = true;
                    echoedPromptText = p->text; // the words that were PASTED: the row may take claude's words below
                    confirmed = ConfirmDeliveredPrompt(s, *p, text, L"transcript");
                    snapshot = s;
                    changed = true; // not quiet like the plain consume: the row's words, its Failed mark or the runner's mode moved
                }
            }
            // Agentmaster (DELIVERY_PLAN.md R7 — the merge classifier's PULL twin): a transcript user
            // line that fold-matched nothing but ENDS WITH an awaited Sent+unechoed prompt is the
            // MERGED submit observed from the pull side (a no-hook session, or a push delivery whose
            // payload was dropped). Same verdict as the push side: the prompt is Failed, the
            // autorunner pauses, and the merged line still records below as the Typed row it is.
            // The line's own timestamp is the staleness filter (a replayed OLD line never vouches).
            if (!alreadyRecorded)
            {
                for (auto& p : s.queue)
                {
                    if (p.origin == PromptOrigin::Autorun && p.status == PromptStatus::Sent && !p.echoed &&
                        p.sentAtUnixMs != 0 &&
                        (observedUnixMs == 0 || observedUnixMs >= p.sentAtUnixMs) &&
                        PromptSwallowedByMessage(text, p.text))
                    {
                        p.status = PromptStatus::Failed;
                        // The INTERRUPT HOLD (DELIVERY.md §14): a backstop pause is STICKY — it cancels any
                        // pending resume, or this very (merged) line would un-pause it below. §22: and it leaves
                        // its record, so the surfaces can say why the runner is Paused.
                        PauseForUndeliveredPrompt(s.autorunner, p.id);
                        mergeTrace = L"[merge-detected] " + ShortId(id) + L" prompt " + ShortId(p.id) +
                                     L" \"" + p.label + L"\" swallowed into a " + std::to_wstring(text.size()) +
                                     L"-char transcript message (pull side - marked Failed, autorunner paused)\n";
                        break;
                    }
                }
            }
            if (!alreadyRecorded)
            {
                // Deduped paths fall through with changed=false — never a duplicate Typed row (and the
                // consume above is bookkeeping-QUIET: no notify, matching the push consume; the state
                // ride-along and the turn boundary come from the scanner's own synths, not from here).
                const int64_t now = NowMs();
                QueuedPrompt typed;
                typed.id = L"recon-" + std::to_wstring(now) + L"-" + std::to_wstring(_typedSeq++);
                typed.text = UnwrapPastedContent(text); // DELIVERY.md §21, as at the push record
                typed.label = MakeLabel(typed.text);
                typed.status = PromptStatus::Sent;
                typed.origin = PromptOrigin::Typed;
                typed.echoed = true; // it IS the message; no further echo expected
                typed.attempts = 1;
                typed.sentAtUnixMs = now;
                s.queue.push_back(std::move(typed));
                TrimQueueHistory(s.queue); // bounded history: only the OLDEST completed entries drop, never queued work
                snapshot = s;
                changed = true;
            }
            // Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): the PULL twin of the push resume. This
            // non-noise user line is "the user's next message" when its OWN transcript timestamp
            // postdates the interrupt marker — the anchor ResumeInterruptHold checks; an unstamped line
            // (observedUnixMs == 0) cannot prove that and never resumes (on a hooked session the push
            // hook resumes; a hookless session with unstamped lines waits for the user's toggle). A merge
            // verdict above wins (it cleared the hold). Runs for a DEDUPED line too (the push already
            // recorded it — a hooked session's normal shape) — idempotent, since a resumed hold is gone.
            if (mergeTrace.empty() && observedUnixMs != 0)
            {
                const AutorunnerMode resumed = ResumeInterruptHold(s.autorunner, observedUnixMs);
                if (resumed != AutorunnerMode::Off)
                {
                    holdTrace = L"[interrupt-resume] " + ShortId(id) + L" autorunner Off -> " + AutorunnerModeLabel(resumed) +
                                L" (your message arrived - transcript line)\n";
                    snapshot = s;
                    changed = true; // a MODE change: the UI toggles repaint + the scheduler's OnObserved sees it
                }
            }
        }
        if (!pullEchoTrace.empty())
        {
            AppendStateLog(L"hooks.log", pullEchoTrace); // outside the lock, like every trace here
        }
        if (!confirmed.line.empty())
        {
            AppendStateLog(L"hooks.log", confirmed.line); // DELIVERY.md §22: the pull side's [delivery-confirmed]
            if (confirmed.runnerBack)
            {
                AppendStateLog(L"autorunner.log", confirmed.line);
            }
        }
        if (!echoedPromptText.empty())
        {
            // DELIVERY.md §20: the pull twin of OnHookEvent's forget — the prompt became a message, so its fill (as
            // pasted: PromptFillBody) leaves the paste journal. Outside the lock: the forget takes it.
            try
            {
                ForgetPastedText(id, PromptFillBody(echoedPromptText));
            }
            catch (...)
            {
                // Rule #18. Recovery: the entry stays until the box's next confirmed clear prunes the journal; the
                // traces and the notify below must still run.
                LogSwallowedException(L"SessionRegistry::NoteExternalPrompt (forget the echoed fill)");
            }
        }
        if (!mergeTrace.empty())
        {
            AppendStateLog(L"hooks.log", mergeTrace);
            AppendStateLog(L"autorunner.log", mergeTrace);
        }
        if (!holdTrace.empty())
        {
            AppendStateLog(L"hooks.log", holdTrace);
            AppendStateLog(L"autorunner.log", holdTrace);
        }
        if (changed)
        {
            _notify(snapshot, HookEvent::UserPromptSubmit);
        }
    }

    void SessionRegistry::NoteInterrupt(const std::wstring& id, int64_t markerUnixMs)
    {
        // The replay belt FIRST (no lock): the scanner sights the marker on every read that ends on
        // it — a restored/adopted session's history replay included — and only a RECENT marker may
        // park anything (InterruptMarkerIsFresh; an unstamped one never can).
        const int64_t now = NowMs();
        if (!InterruptMarkerIsFresh(markerUnixMs, now))
        {
            return;
        }
        SessionInfo snapshot;
        AutorunnerMode held = AutorunnerMode::Off;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end() || !it->second.Info().live)
            {
                return; // unknown / archived: nothing to drive, nothing to park
            }
            auto& s = it->second.Mut(); // PRESSURE_POINTS.md §6: a fresh interrupt marker (rare) may take the hold: written through Mut()
            if (!TakeInterruptHold(s.autorunner, markerUnixMs))
            {
                return; // already Off — the user's own Off, or an existing hold (idempotent, quiet)
            }
            held = s.autorunner.interruptHeldMode;
            snapshot = s;
        }
        const std::wstring line = L"[interrupt-hold] " + ShortId(id) + L" autorunner " + AutorunnerModeLabel(held) +
                                  L" -> Off (you interrupted the turn; resumes to " + AutorunnerModeLabel(held) +
                                  L" on your next message - setting the mode yourself cancels that)\n";
        AppendStateLog(L"hooks.log", line);
        AppendStateLog(L"autorunner.log", line);
        // Outside the lock, like every notify: the header toggle / overlay / board card repaint Off,
        // and the scheduler's OnObserved reads Off — BEFORE the interrupt's synthesized Stop can reach
        // the advance seam (the scanner parses the marker before it reconciles, and this runs inside
        // that parse), so DecideAdvance can only ever answer "autorunner off".
        _notify(snapshot, HookEvent::Unknown);
    }

    ObserverToken SessionRegistry::AddObserver(RegistryObserver observer)
    {
        std::lock_guard guard{ _mtx };
        const ObserverToken token = _nextObserverId++;
        _observers.emplace_back(token, std::move(observer));
        return token;
    }

    void SessionRegistry::RemoveObserver(ObserverToken token)
    {
        std::lock_guard guard{ _mtx };
        _observers.erase(
            std::remove_if(_observers.begin(), _observers.end(), [token](const auto& o) { return o.first == token; }),
            _observers.end());
    }

    void SessionRegistry::SetDefaultAutorunnerMode(AutorunnerMode mode)
    {
        std::lock_guard guard{ _mtx };
        _defaultAutorunnerMode = mode;
    }

    void SessionRegistry::SetAdvanceHandler(AdvanceHandler handler)
    {
        std::lock_guard guard{ _mtx };
        _advance = std::move(handler);
    }

    AdoptionToken SessionRegistry::AddAdoptionHandler(AdoptionHandler handler)
    {
        std::lock_guard guard{ _mtx };
        const AdoptionToken token = _nextAdopterId++;
        _adopters.emplace_back(token, std::move(handler));
        return token;
    }

    void SessionRegistry::RemoveAdoptionHandler(AdoptionToken token)
    {
        std::lock_guard guard{ _mtx };
        _adopters.erase(
            std::remove_if(_adopters.begin(), _adopters.end(), [token](const auto& a) { return a.first == token; }),
            _adopters.end());
    }

    void SessionRegistry::SetInjector(const std::wstring& id, Injector injector)
    {
        std::lock_guard guard{ _mtx };
        if (injector)
        {
            _injectors[id] = std::move(injector);
        }
        else
        {
            _injectors.erase(id);
        }
    }

    bool SessionRegistry::Inject(const std::wstring& id, const std::wstring& text) const
    {
        Injector fn;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _injectors.find(id);
            if (it == _injectors.end())
            {
                return false;
            }
            fn = it->second; // copy so we call it outside the lock
        }
        if (!fn)
        {
            return false;
        }
        try
        {
            fn(text);
        }
        catch (...)
        {
            // Forensics: the stdin injector. `false` is the Rule-#4 contract (the caller rolls the
            // prompt back to Pending rather than stranding a phantom `Sent`), so the recovery is
            // correct but the CAUSE was invisible — a dead ConptyConnection and a genuine bug look
            // identical from the queue's side.
            LogSwallowedException(L"SessionRegistry::Inject");
            return false;
        }
        return true;
    }

    bool SessionRegistry::HasInjector(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        return _injectors.find(id) != _injectors.end();
    }

    void SessionRegistry::SetPromptSubmitter(const std::wstring& id, PromptSubmitter submitter)
    {
        std::lock_guard guard{ _mtx };
        if (submitter)
        {
            _submitters[id] = std::move(submitter);
        }
        else
        {
            _submitters.erase(id);
        }
    }

    // Agentmaster (DELIVERY_PLAN.md R8 — the VERIFIED PRESSER): same shape + lifetime as the
    // submitter above.
    void SessionRegistry::SetEnterPresser(const std::wstring& id, EnterPresser presser)
    {
        std::lock_guard guard{ _mtx };
        if (presser)
        {
            _pressers[id] = std::move(presser);
        }
        else
        {
            _pressers.erase(id);
        }
    }

    bool SessionRegistry::PressEnterVerified(const std::wstring& id, const std::wstring& promptId, const std::wstring& promptText)
    {
        EnterPresser presser;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _pressers.find(id);
            if (it == _pressers.end() || !it->second)
            {
                return false; // no presser bound — the caller keeps the historical raw Inject("\r")
            }
            presser = it->second; // copy under the lock, invoke outside it (the Inject recipe)
        }
        try
        {
            presser(id, promptId, promptText);
        }
        catch (...)
        {
            // Rule #18 — and the press dispatch is a rescue path: a throw here means the eaten-CR
            // rescue silently died for this session. The attempt is still spent by the caller, so
            // the give-up ladder eventually surfaces it either way.
            LogSwallowedException(L"SessionRegistry::PressEnterVerified");
        }
        return true;
    }

    // Agentmaster (DELIVERY.md): atomically claim the per-session delivery gate for `tag`. See
    // the header for the contract; the log lines here are the gate's observability.
    bool SessionRegistry::TryOpenDeliveryGate(const std::wstring& id, const std::wstring& tag)
    {
        if (tag.empty())
        {
            return false; // an ownerless gate could never be owner-matched closed — refuse
        }
        bool reclaimed = false;
        std::wstring prevTag;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                return false; // unknown session — nothing to deliver into
            }
            if (DeliveryGateOpen(it->second.Info(), NowMs()))
            {
                return false; // held (unexpired) — exactly ONE operation may own the box
            }
            auto& s = it->second.Mut(); // PRESSURE_POINTS.md §6: the gate opens below — a write
            if (!s.deliveryPromptId.empty())
            {
                // Open but past kDeliveryGateTimeoutMs (or future-stamped): the holder died
                // without closing (a page torn down mid-swap). Reclaim — fail-open by design.
                reclaimed = true;
                prevTag = s.deliveryPromptId;
            }
            s.deliveryPromptId = tag;
            s.deliveryOpenedUnixMs = NowMs();
        }
        if (reclaimed)
        {
            AppendStateLog(L"hooks.log",
                           L"[gate] " + ShortId(id) + L" reclaimed an EXPIRED delivery gate (was held by " +
                               ShortId(prevTag) + L" past " + std::to_wstring(kDeliveryGateTimeoutMs / 1000) + L"s)\n");
        }
        return true;
    }

    void SessionRegistry::CloseDeliveryGate(const std::wstring& id, const std::wstring& tag)
    {
        SessionInfo snapshot;
        bool closed = false;
        bool stale = false;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _sessions.find(id);
            if (it == _sessions.end())
            {
                return;
            }
            const SessionInfo& s = it->second.Info(); // read-only until the close below (PRESSURE_POINTS.md §6)
            if (s.deliveryPromptId.empty())
            {
                return; // already closed (a double close, or an Upsert re-key wiped the transient
                        // fields) — a QUIET no-op, never a phantom wake-up
            }
            if (s.deliveryPromptId != tag)
            {
                stale = true; // someone else's claim (expiry-reclaimed while this holder ran) —
                              // NEVER clear a younger delivery's hold
            }
            else
            {
                SessionInfo& w = it->second.Mut();
                w.deliveryPromptId.clear();
                w.deliveryOpenedUnixMs = 0;
                snapshot = w;
                closed = true;
            }
        }
        if (stale)
        {
            AppendStateLog(L"hooks.log", L"[gate] " + ShortId(id) + L" stale close ignored (tag " + ShortId(tag) + L" no longer owns the gate)\n");
            return;
        }
        if (closed)
        {
            // The wake-up (DELIVERY.md): OnObserved re-requests the advance this open gate held,
            // and re-arms the Enter-retry watch if the just-resolved send is still unacknowledged.
            _notify(snapshot, HookEvent::Unknown);
        }
    }

    bool SessionRegistry::DeliveryGateHeld(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        return it != _sessions.end() && DeliveryGateOpen(it->second.Info(), NowMs());
    }

    // Agentmaster (DELIVERY.md §12): see the header. Owner-matched re-stamp — an EXPIRED gate whose
    // tag is still ours revives (the holder was alive all along, just starved of a thread); any
    // other tag (or a closed gate) refuses, and the caller must abort its delivery.
    bool SessionRegistry::RevalidateDeliveryGate(const std::wstring& id, const std::wstring& tag)
    {
        if (tag.empty())
        {
            return false;
        }
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end() || it->second.Info().deliveryPromptId != tag)
        {
            return false; // closed, or a newer attempt reclaimed it — this carrier no longer owns the box
        }
        it->second.Mut().deliveryOpenedUnixMs = NowMs(); // revive/extend the claim (quiet — nothing changed for observers)
        return true;
    }

    // Agentmaster (DELIVERY.md §12 — INJECTION EVIDENCE): see the header. Quiet by design (the
    // [delivered] log line at the call site is the observability; the echo machinery carries the
    // visible consequences).
    void SessionRegistry::MarkPromptInjected(const std::wstring& id, const std::wstring& promptId, const std::wstring& committedRender, bool commitVerified)
    {
        if (promptId.empty())
        {
            return;
        }
        std::lock_guard guard{ _mtx };
        const auto it = _sessions.find(id);
        if (it == _sessions.end())
        {
            return;
        }
        for (auto& p : it->second.Mut().queue) // PRESSURE_POINTS.md §6: a write (rare: one per delivery)
        {
            if (p.id == promptId && p.status == PromptStatus::Sent)
            {
                p.injectedAtUnixMs = NowMs();
                p.commitVerified = commitVerified; // §22: overwritten like the render below, for the same reason
                // DELIVERY.md §20: ALWAYS overwritten, never merged — the render describes THIS injection
                // only, so an exact commit (or an unverified one) must clear the placeholder an earlier,
                // rolled-back attempt left. The stamp above is what TrustedCommittedRender anchors on.
                p.committedRender = committedRender;
                break;
            }
        }
    }

    // Agentmaster (PENDING_INPUT.md §9): the ONE send seam. See the header for the contract.
    // Agentmaster (DELIVERY.md): now also the gate's opening seam — exactly one delivery may be
    // in flight per session, decided HERE (synchronously, before anything marshals), so a racing
    // second submit is declined instead of marshalled-then-declined (the mark/decline/rollback
    // livelock the 07:27 incident recorded).
    bool SessionRegistry::SubmitPrompt(const PromptSubmission& submission)
    {
        // Agentmaster (MESSAGING.md §21.65): nothing to type is never a delivery. A voice note whose words are still being
        // transcribed holds its place in the queue with an EMPTY text; every sender skips such a prompt, and this is the belt under
        // them: an empty submission would still run the draft swap and press Enter into the box (into a menu, that Enter SELECTS
        // the highlighted option). Refused before the gate opens, so nothing is claimed and nothing has to be closed; the caller
        // rolls its Sent mark back as for any refusal.
        if (submission.text.empty())
        {
            AppendStateLog(L"hooks.log",
                           L"[gate] " + ShortId(submission.sessionId) + L" submit refused: prompt " + ShortId(submission.promptId) +
                               L" has no words to type (a voice note still being transcribed?) - its caller rolls it back\n");
            return false;
        }
        // Agentmaster (DELIVERY.md §12): stamp a process-monotonic nonce so THIS delivery attempt
        // owns a UNIQUE gate tag — a reclaim + resend of the same prompt mints a new tag, and a
        // stale first attempt then fails its RevalidateDeliveryGate top guard instead of adopting
        // the resend's claim. The stamped COPY is what flows to the submitter/fallback, so the
        // hosting window's close derives the identical tag.
        PromptSubmission stamped = submission;
        {
            std::lock_guard guard{ _mtx };
            stamped.submitNonce = ++_submitSeq;
        }
        const std::wstring tag = DeliveryGateTagFor(stamped);
        if (!TryOpenDeliveryGate(stamped.sessionId, tag))
        {
            AppendStateLog(L"hooks.log",
                           L"[gate] " + ShortId(stamped.sessionId) + L" submit declined: the box is owned (delivery/clear in flight) - prompt " +
                               ShortId(stamped.promptId) + L" stays with its caller's rollback\n");
            return false;
        }
        PromptSubmitter fn;
        {
            std::lock_guard guard{ _mtx };
            const auto it = _submitters.find(stamped.sessionId);
            if (it != _submitters.end())
            {
                fn = it->second; // copy so we call it outside the lock (it may hop to a UI thread)
            }
        }
        if (!fn)
        {
            // No hosting window registered one (an older window, a test/CLI host, a session bound
            // by something other than the launch seam): the historical path, verbatim — and the
            // inject IS the whole delivery here, so the gate resolves synchronously.
            const bool ok = Inject(stamped.sessionId, BuildPromptSubmission(stamped.text));
            if (ok)
            {
                MarkPromptInjected(stamped.sessionId, stamped.promptId); // §12: the inject IS the delivery here
                AppendStateLog(L"hooks.log", L"[delivered] " + ShortId(stamped.sessionId) + L" prompt " + ShortId(stamped.promptId) + L" (direct inject)\n");
            }
            CloseDeliveryGate(stamped.sessionId, tag);
            return ok;
        }
        try
        {
            const bool accepted = fn(stamped);
            if (!accepted)
            {
                CloseDeliveryGate(stamped.sessionId, tag); // nothing was or will be sent
            }
            // accepted == true: the hosting window owns the outcome — it closes the gate when the
            // swap RESOLVES (delivered / aborted), on every exit path (DELIVERY.md §3).
            return accepted;
        }
        catch (...)
        {
            // Same contract + reasoning as Inject's guard above: `false` makes the caller roll the
            // prompt back to Pending, so the queue stays honest, but the throw itself must not be
            // lost (Rule #18) — a submitter that dies looks identical to a torn-down window here.
            LogSwallowedException(L"SessionRegistry::SubmitPrompt");
            CloseDeliveryGate(stamped.sessionId, tag);
            return false;
        }
    }

    void SessionRegistry::RollbackPromptToPending(const std::wstring& id, const std::wstring& promptId, bool refundAutoSend)
    {
        if (promptId.empty())
        {
            return;
        }
        Update(id, [&](SessionInfo& ss) {
            for (auto& p : ss.queue)
            {
                if (p.id != promptId)
                {
                    continue;
                }
                if (p.status != PromptStatus::Sent)
                {
                    break; // already handled elsewhere — never resurrect a resolved prompt
                }
                p.status = PromptStatus::Pending;
                p.echoed = false;
                p.injectedAtUnixMs = 0; // §12: a rolled-back prompt's next send is a fresh delivery
                p.committedRender.clear(); // §20: that delivery verifies (and records) its own render
                p.commitVerified = false; // §22: ...and proves its own commit
                if (p.attempts > 0)
                {
                    p.attempts -= 1;
                }
                if (refundAutoSend && ss.autorunner.autoSendsThisRun > 0)
                {
                    ss.autorunner.autoSendsThisRun -= 1;
                }
                break;
            }
        });
    }

    void SessionRegistry::NoteHumanInput(const std::wstring& id, int64_t unixMs)
    {
        std::lock_guard guard{ _mtx };
        _lastHumanInput[id] = unixMs;
    }

    int64_t SessionRegistry::LastHumanInputUnixMs(const std::wstring& id) const
    {
        std::lock_guard guard{ _mtx };
        const auto it = _lastHumanInput.find(id);
        return it == _lastHumanInput.end() ? 0 : it->second;
    }
}
