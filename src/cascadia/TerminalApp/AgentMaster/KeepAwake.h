// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — KEEP AWAKE (AGENT_MANAGER.md "Keep Awake"; the user's picks of 2026-12-04): ONE app-wide mode — Off, Always or
// While running — that keeps this PC and its display from sleeping, shown and changed by every surface that offers it (each
// window's Agent Manager button, the side panel's ⋯ menu and the tab row's ▾ menu). Every start begins Off: the mode is never
// saved.
//
// Why one owner: all of Agentmaster's windows run on the ONE UI thread of the WindowEmperor, and SetThreadExecutionState (what
// each window's Agent Manager page used before) is a per-THREAD flag. So the windows' per-window modes all wrote one flag: a
// window switched to Off released the hold another window had set (whose button stayed green), and a window closed while it
// held left the PC awake with no button showing it. The hub below is the only holder, and it holds through a Windows POWER
// REQUEST (PowerCreateRequest), which belongs to the process rather than a thread, can be set and cleared from any thread, ends
// with the process, and names itself in `powercfg /requests`.
//
// Two halves:
//   - the PURE rule (header-only, harness-tested): what each mode holds, the button's cycle, the menu row's arrow steps, the
//     tone a surface paints, the words and tokens;
//   - the HUB (KeepAwake.cpp): the mode, the hold, the fleet check for While running (a coalesced lean read of the live
//     sessions after any registry change), and the listeners every window repaints from.
//
// Plain C++ like the rest of AgentMaster/ (no WinRT); its .cpp builds without the precompiled header.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Agentmaster
{
    class SessionRegistry;
    struct SessionInfo;

    // ---- The pure rule ------------------------------------------------------------------------------------------------------

    // What the user picked. The order is the Agent Manager button's click cycle and the menus' segment order (kKeepAwakeModes).
    enum class KeepAwakeMode : uint8_t
    {
        Off, // the PC sleeps as usual — the mode every start begins with
        Always, // hold the PC and its display awake for as long as the app runs
        WhileRunning, // hold only while at least one OPEN session is Running, so the PC can still sleep once every agent rests
    };

    // What a surface paints for the current (mode, hold) pair — the Agent Manager button's three looks, kept for the menus' row.
    enum class KeepAwakeTone : uint8_t
    {
        Off, // the default chrome: nothing is asked
        Holding, // green: the PC is held awake right now
        Armed, // amber: While running, but no session is running, so nothing is held yet — or a hold Windows refused
    };

    // Every mode, in the order the button's clicks visit them and the menus' segmented row shows them (left to right).
    inline constexpr KeepAwakeMode kKeepAwakeModes[] = { KeepAwakeMode::Off, KeepAwakeMode::Always, KeepAwakeMode::WhileRunning };

    // How long the hub waits after a registry change before it reads the fleet again in While running. One read per window of
    // changes, so a busy fleet (hundreds of changes a second at startup) costs a couple of lean reads a second at most, while a
    // session that starts or stops running is reflected within half a second — far below any sleep timeout Windows offers.
    inline constexpr uint32_t kKeepAwakeCoalesceMs = 500;

    // Whether `mode` wants the PC held awake now.
    //   mode       - the picked mode.
    //   anyRunning - whether any OPEN session is Running now (only While running reads it; KeepAwakeAnyLiveRunning).
    //   returns    - true for Always; for While running exactly when `anyRunning`; false for Off.
    //   throws     - nothing.
    constexpr bool KeepAwakeWantsHold(KeepAwakeMode mode, bool anyRunning) noexcept
    {
        return mode == KeepAwakeMode::Always || (mode == KeepAwakeMode::WhileRunning && anyRunning);
    }

    // The Agent Manager button's click: the mode after `mode` in the cycle Off → Always → While running → Off. A stored value
    // outside the enum (never produced) steps to Off, the safe end.
    //   mode    - the mode the button shows.
    //   returns - the next mode.
    //   throws  - nothing.
    constexpr KeepAwakeMode KeepAwakeNextMode(KeepAwakeMode mode) noexcept
    {
        switch (mode)
        {
        case KeepAwakeMode::Off:
            return KeepAwakeMode::Always;
        case KeepAwakeMode::Always:
            return KeepAwakeMode::WhileRunning;
        default:
            return KeepAwakeMode::Off;
        }
    }

    // The menus' segmented row under the keyboard: ← moves one segment left, → one segment right, and an end stays put (a
    // segmented control does not wrap, unlike the button's cycle — a held → never jumps back to Off).
    //   mode      - the mode the row shows.
    //   direction - negative for ←, positive for →, 0 for no move.
    //   returns   - the mode of the segment the key lands on.
    //   throws    - nothing.
    constexpr KeepAwakeMode KeepAwakeStepMode(KeepAwakeMode mode, int direction) noexcept
    {
        const int count = static_cast<int>(sizeof(kKeepAwakeModes) / sizeof(kKeepAwakeModes[0]));
        int index = 0;
        for (int i = 0; i < count; ++i)
        {
            if (kKeepAwakeModes[i] == mode)
            {
                index = i;
            }
        }
        index += direction < 0 ? -1 : (direction > 0 ? 1 : 0);
        index = index < 0 ? 0 : (index >= count ? count - 1 : index);
        return kKeepAwakeModes[index];
    }

    // The look of a surface for the pair it shows.
    //   mode    - the picked mode.
    //   held    - whether the hub holds the PC awake now (KeepAwakeHub::Held).
    //   returns - Off for Off; Holding while held; Armed otherwise (While running with nothing running, or a refused hold —
    //             amber then says "asked, but not holding", which is the truth in both cases).
    //   throws  - nothing.
    constexpr KeepAwakeTone KeepAwakeToneOf(KeepAwakeMode mode, bool held) noexcept
    {
        if (mode == KeepAwakeMode::Off)
        {
            return KeepAwakeTone::Off;
        }
        return held ? KeepAwakeTone::Holding : KeepAwakeTone::Armed;
    }

    // The mode's word on the menus' segments, in the menu line's accessible status and in the docs: "Off", "Always",
    // "While running" (the Agent Manager button's tooltip names the modes with the same words).
    //   mode    - the mode.
    //   returns - a static string (never null).
    //   throws  - nothing.
    constexpr const wchar_t* KeepAwakeModeLabel(KeepAwakeMode mode) noexcept
    {
        switch (mode)
        {
        case KeepAwakeMode::Always:
            return L"Always";
        case KeepAwakeMode::WhileRunning:
            return L"While running";
        default:
            return L"Off";
        }
    }

    // The mode's machine word: the last part of a segment's AutomationId (am.side.keepAwake.<token>) and the word in hooks.log's
    // [keep-awake] lines. Never localized, never renamed once shipped (the e2e driver and log readers match it).
    //   mode    - the mode.
    //   returns - "off", "always" or "whileRunning" (a static string, never null).
    //   throws  - nothing.
    constexpr const wchar_t* KeepAwakeModeToken(KeepAwakeMode mode) noexcept
    {
        switch (mode)
        {
        case KeepAwakeMode::Always:
            return L"always";
        case KeepAwakeMode::WhileRunning:
            return L"whileRunning";
        default:
            return L"off";
        }
    }

    // The mode's icon, a Segoe Fluent Icons (and Segoe MDL2 Assets) code point that every surface draws: the Agent Manager button
    // and the menus' Keep awake rows. Off is the moon (QuietHours, U+E708), Always the power button (PowerButton, U+E7E8), While
    // running the play arrow (Play, U+E768). ⚠ Not U+EC46 for Always: the button drew it until 2026-12-04 under the name
    // "PowerButton", but in both icon fonts it is a second, smaller moon — "asleep" beside Off's moon, for the one mode that never
    // sleeps.
    //   mode    - the mode.
    //   returns - a static one-character string (never null).
    //   throws  - nothing.
    constexpr const wchar_t* KeepAwakeModeGlyph(KeepAwakeMode mode) noexcept
    {
        switch (mode)
        {
        case KeepAwakeMode::Always:
            return L"\xE7E8";
        case KeepAwakeMode::WhileRunning:
            return L"\xE768";
        default:
            return L"\xE708";
        }
    }

    // The reason Windows lists for the hold (`powercfg /requests`, under SYSTEM and DISPLAY), so a user who wonders why the PC
    // does not sleep finds Agentmaster and the mode that holds it.
    //   mode    - the mode that holds (Always or While running; Off never holds, and gets the Always words if asked).
    //   returns - the reason text.
    //   throws  - std::bad_alloc only.
    std::wstring KeepAwakePowerReason(KeepAwakeMode mode);

    // While running's question: is any OPEN session Running now? Archived records (`live == false`) never count — a session the
    // user closed mid-turn keeps no PC awake.
    //   records - the live records (SessionRegistry::SharedLiveForScan); null pointers are skipped.
    //   returns - true when one of them is live and Running.
    //   throws  - nothing.
    bool KeepAwakeAnyLiveRunning(const std::vector<std::shared_ptr<const SessionInfo>>& records) noexcept;

    // ---- The hub --------------------------------------------------------------------------------------------------------

    // What "holding" does — the seam between the hub's rule and the operating system. The app's is a Windows power request
    // (MakeWindowsKeepAwakePower); the test harness passes its own, so no test ever keeps the machine awake.
    struct KeepAwakePower
    {
        // Start the hold, or keep it with new words when one is already held (the reason follows the mode). Called by the hub
        // under its evaluation lock, never concurrently with `release`.
        //   reason  - the words Windows should list (KeepAwakePowerReason).
        //   returns - true when the PC is held awake after the call; false when the system refused (the hub then shows Armed).
        //   throws  - must not throw (the hub contains it anyway and treats it as a refusal).
        std::function<bool(const std::wstring& reason)> hold;
        // End the hold; nothing when none is held (idempotent). Called under the hub's evaluation lock.
        //   throws - must not throw (contained like `hold`).
        std::function<void()> release;
    };

    // The Windows backend: one power request at a time, SystemRequired + DisplayRequired — the same pair the Agent Manager
    // button set with ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED, so the PC and its display stay on exactly as before. A change
    // of words makes the new request before closing the old one, so the hold never lapses in between. Failures are logged to
    // hooks.log as [keep-awake] lines.
    //   returns - the backend (its handle lives in shared state the two functions own; it is closed with the last copy).
    //   throws  - std::bad_alloc only.
    KeepAwakePower MakeWindowsKeepAwakePower();

    // The one app-wide Keep Awake (SharedKeepAwake) — or a test's own. Thread-safe: every member may be called from any thread.
    // ⚠ The hub never touches XAML: a window LISTENS (AddListener) and hops to its own UI thread to repaint (TerminalPage::
    // _ApplyKeepAwakeShown), re-reading Mode() and Held() there, so out-of-order hops still end on the true state.
    class KeepAwakeHub
    {
    public:
        // Called after the (mode, held) pair a surface shows changed — on the thread that changed it (a click's UI thread, or
        // the coalescing timer's pool thread). It must be cheap and must not call back into the hub synchronously in a way that
        // waits (a listener that hops to a dispatcher, as the windows do, is the intended shape).
        using Listener = std::function<void()>;

        // A hub that starts Off, holds nothing and reads no fleet until Attach.
        //   power - the hold backend (MakeWindowsKeepAwakePower, or a test's); empty functions make every hold a refusal.
        //   throws - std::bad_alloc only.
        explicit KeepAwakeHub(KeepAwakePower power);

        // Detaches the registry observer, stops the coalescing timer (waiting for a callback in flight), and releases a hold
        // still held. The app's hub is leaked on purpose (a process-lifetime singleton, like SharedEngine) and never gets here;
        // a test's hub does, so a test leaves neither a dangling observer nor a held power request behind.
        // Never throws (each step is contained and logged).
        ~KeepAwakeHub();

        KeepAwakeHub(const KeepAwakeHub&) = delete;
        KeepAwakeHub& operator=(const KeepAwakeHub&) = delete;

        // The mode every surface shows.
        //   returns - the current mode (Off until a pick). Never throws.
        KeepAwakeMode Mode() const noexcept;

        // Whether the PC is held awake right now (the green look) — false for Off, for While running with nothing running, and
        // after a hold Windows refused.
        //   returns - the hold. Never throws.
        bool Held() const noexcept;

        // A user's pick, from any surface: sets the mode, re-judges the hold AT ONCE on the caller's thread (While running reads
        // the fleet now, so the button turns green or amber in the same click), and tells every listener. A pick equal to the
        // current mode still re-judges (cheap) but tells nobody. Logs one [keep-awake] line in hooks.log per real change.
        //   mode   - the mode picked.
        //   origin - where the pick came from, for the log line ("the side panel menu", "the tab row menu", "the Agent Manager
        //            button"); may be empty.
        //   throws - nothing: a failing read, hold or listener is logged (Rule #18) and the mode stays set.
        void SetMode(KeepAwakeMode mode, std::wstring_view origin) noexcept;

        // Ties the hub to the engine's registry, once per hub: one registry observer that, while the mode is While running,
        // arms a one-shot timer (kKeepAwakeCoalesceMs) whose callback re-judges the hold from a fresh lean read. The
        // notification's own snapshot is never trusted: notifications from different threads can arrive out of order, and a
        // fresh read after the burst cannot be stale. A second call (any registry) changes nothing.
        //   registry - the registry to observe; null does nothing.
        //   throws   - nothing (a failure to create the timer is logged; While running then re-judges only on a pick).
        void Attach(std::shared_ptr<SessionRegistry> registry) noexcept;

        // Re-judge the hold now, on the caller's thread: reads the fleet when the mode is While running, starts, re-words or ends
        // the hold, and tells the listeners when the (mode, held) pair changed. The timer's work; SetMode calls it; the harness
        // calls it to skip the timer's wait.
        //   throws - nothing (contained and logged).
        void Reevaluate() noexcept;

        // Register a listener (see Listener). The windows register at engine init and remove theirs in ~TerminalPage (Rule #10).
        //   listener - the callback; an empty one is ignored.
        //   returns  - a token for RemoveListener (never reused), or 0 when nothing was added.
        //   throws   - std::bad_alloc only.
        uint64_t AddListener(Listener listener);

        // Remove a listener; an unknown or zero token is a quiet no-op. A call already in progress on another thread may still
        // complete after this returns (the list is copied before calling), so a listener must hold only weak references.
        //   token  - AddListener's value.
        //   throws - nothing.
        void RemoveListener(uint64_t token) noexcept;

    private:
        // A registry change: arms the coalescing timer when the mode reads the fleet (While running) and no evaluation is
        // already on its way. Called on the registry's notifying threads, outside its lock. Never throws.
        void _NoteFleetChanged() noexcept;

        // Tell every listener, outside every lock; a throwing listener is logged and the others still run. Never throws.
        void _Notify() noexcept;

        // The thread pool's timer callback lives in KeepAwake.cpp with the pool's exact signature (PTP_TIMER_CALLBACK), which
        // this header cannot spell without <windows.h>; it clears _evalArmed before it re-judges, so it needs the private state.
        friend struct KeepAwakeTimerTrampoline;

        KeepAwakePower _power; // the hold backend; called only under _evalMtx
        std::atomic<KeepAwakeMode> _mode{ KeepAwakeMode::Off }; // the picked mode (read lock-free by the observer and the surfaces)
        std::atomic<bool> _held{ false }; // whether the backend holds now (the surfaces' green); written under _evalMtx
        std::atomic<bool> _evalArmed{ false }; // an evaluation is scheduled on the timer (coalesces a burst of registry changes)

        // Serializes evaluations: the backend calls, _heldReason and the last told pair. A pick on the UI thread and the timer's
        // pool thread can both evaluate; the second waits for the first, then reads the fleet itself.
        mutable std::mutex _evalMtx;
        std::wstring _heldReason; // the words of the hold now held ("" when none); guarded by _evalMtx
        // The words Windows refused in this episode ("" = none): not asked again until the hub stops wanting a hold (the mode
        // goes Off, or While running sees no session running) or the words change with the mode, so a refusal never repeats
        // (with its log line) after every burst of registry changes. Guarded by _evalMtx.
        std::wstring _refusedReason;
        KeepAwakeMode _toldMode{ KeepAwakeMode::Off }; // the pair the listeners last heard — a change of either tells them again
        bool _toldHeld{ false }; // (both guarded by _evalMtx)

        // Guards the attachment and the listeners (never held while calling out).
        mutable std::mutex _mtx;
        std::shared_ptr<SessionRegistry> _registry; // the observed registry (null until Attach)
        uint64_t _registryObserver{ 0 }; // its observer token (0 = none)
        void* _timer{ nullptr }; // the coalescing PTP_TIMER (an opaque pointer, so this header stays free of <windows.h>)
        std::vector<std::pair<uint64_t, Listener>> _listeners; // the windows' repaint hops, with their tokens
        uint64_t _nextListener{ 1 }; // the next listener token (monotonic, never reused; 0 means "none")
    };

    // The app's one Keep Awake: created on first use with the Windows backend, leaked on purpose (it lives as long as the process,
    // and a power request ends with the process anyway), attached to the engine's registry by SharedEngine's wiring.
    //   returns - the hub. Thread-safe (a function-local static).
    //   throws  - std::bad_alloc on the first call only.
    KeepAwakeHub& SharedKeepAwake();
}
