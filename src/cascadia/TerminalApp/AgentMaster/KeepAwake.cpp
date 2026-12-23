// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — KEEP AWAKE's hub and its Windows backend. The contract, and why there is ONE hub for the whole app, are in
// KeepAwake.h; the behavior the user sees is AGENT_MANAGER.md "Keep Awake".
//
// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing).

#include "KeepAwake.h"

#include "ClaudeSpawn.h" // AppendStateLog (hooks.log's [keep-awake] lines), LogSwallowedException (Rule #18)
#include "HookEvents.h" // HookEvent — the registry observer's second parameter
#include "SessionModels.h" // SessionInfo, SessionState
#include "SessionRegistry.h" // the observed registry: AddObserver / RemoveObserver / SharedLiveForScan

#include <windows.h>

#include <string>

namespace Agentmaster
{
    std::wstring KeepAwakePowerReason(KeepAwakeMode mode)
    {
        // Plain ASCII words: powercfg prints them in the console's code page.
        if (mode == KeepAwakeMode::WhileRunning)
        {
            return L"Agentmaster Keep Awake: While running - a Claude Code session is running";
        }
        return L"Agentmaster Keep Awake: Always";
    }

    bool KeepAwakeAnyLiveRunning(const std::vector<std::shared_ptr<const SessionInfo>>& records) noexcept
    {
        for (const auto& record : records)
        {
            // `live` is checked although SharedLiveForScan hands out live records only: the rule is "an OPEN session runs",
            // and it must hold for any list a caller passes.
            if (record && record->live && record->state == SessionState::Running)
            {
                return true;
            }
        }
        return false;
    }

    namespace
    {
        // The Windows backend's state, shared by its hold and release functions (and freed with the last copy of either).
        struct WindowsPowerRequest
        {
            std::mutex mtx; // guards the two members below; the hub already serializes its calls, this keeps copies safe too
            HANDLE handle{ nullptr }; // the request that holds now (null = nothing held)
            std::wstring reason; // its words, so an unchanged reason makes no new request
        };

        // End one power request: both requirements cleared, then the handle closed (closing alone would end it as well; the
        // clears make the end explicit and immediate). Never throws.
        //   handle - a request PowerCreateRequest made; not null.
        void EndPowerRequest(HANDLE handle) noexcept
        {
            ::PowerClearRequest(handle, PowerRequestSystemRequired);
            ::PowerClearRequest(handle, PowerRequestDisplayRequired);
            ::CloseHandle(handle);
        }

        // One hooks.log line about the hold, contained: a log that cannot be written must not cost the hold. Never throws.
        //   line - the line, with its trailing newline.
        void LogKeepAwake(const std::wstring& line) noexcept
        {
            try
            {
                AppendStateLog(L"hooks.log", line);
            }
            catch (...)
            {
                LogSwallowedException(L"keep-awake log line"); // Rule #18; recovery: the line is lost, the hold is not
            }
        }
    }

    KeepAwakePower MakeWindowsKeepAwakePower()
    {
        auto state = std::make_shared<WindowsPowerRequest>();
        KeepAwakePower power;
        power.hold = [state](const std::wstring& reason) noexcept -> bool {
            try
            {
                std::lock_guard lock{ state->mtx };
                if (state->handle && state->reason == reason)
                {
                    return true; // already held with these words
                }
                // REASON_CONTEXT takes a writable string; Windows copies it during the call, so a local copy is enough.
                std::wstring text{ reason };
                REASON_CONTEXT context{};
                context.Version = POWER_REQUEST_CONTEXT_VERSION;
                context.Flags = POWER_REQUEST_CONTEXT_SIMPLE_STRING;
                context.Reason.SimpleReasonString = text.data();
                const HANDLE request = ::PowerCreateRequest(&context);
                if (request == nullptr || request == INVALID_HANDLE_VALUE)
                {
                    const DWORD error = ::GetLastError();
                    LogKeepAwake(L"[keep-awake] PowerCreateRequest failed (error " + std::to_wstring(error) + L"); " +
                                 (state->handle ? L"the hold already in place stays\n" : L"nothing is held\n"));
                    return state->handle != nullptr; // a re-word that failed keeps the older hold, which still holds
                }
                if (!::PowerSetRequest(request, PowerRequestSystemRequired))
                {
                    // Without SystemRequired the PC can sleep: this request is no hold at all.
                    const DWORD error = ::GetLastError();
                    ::CloseHandle(request);
                    LogKeepAwake(L"[keep-awake] PowerSetRequest(SystemRequired) failed (error " + std::to_wstring(error) + L"); " +
                                 (state->handle ? L"the hold already in place stays\n" : L"nothing is held\n"));
                    return state->handle != nullptr;
                }
                if (!::PowerSetRequest(request, PowerRequestDisplayRequired))
                {
                    // The PC stays awake, only its display may still turn off: a partial hold beats none, so it is kept.
                    LogKeepAwake(L"[keep-awake] PowerSetRequest(DisplayRequired) failed (error " + std::to_wstring(::GetLastError()) +
                                 L"); the PC is held awake, its display may still turn off\n");
                }
                // The new request holds before the old one ends, so a change of words never lets the PC sleep in between.
                if (state->handle)
                {
                    EndPowerRequest(state->handle);
                }
                state->handle = request;
                state->reason = reason;
                return true;
            }
            catch (...)
            {
                // std::system_error from the mutex, std::bad_alloc from a string: no new request was made.
                LogSwallowedException(L"keep-awake power hold"); // Rule #18; the hub shows the hold as refused
                return false;
            }
        };
        power.release = [state]() noexcept {
            try
            {
                std::lock_guard lock{ state->mtx };
                if (state->handle)
                {
                    EndPowerRequest(state->handle);
                    state->handle = nullptr;
                    state->reason.clear();
                }
            }
            catch (...)
            {
                // Only the mutex can throw here (std::system_error): the request stays until the process ends, where Windows
                // ends it with the handle.
                LogSwallowedException(L"keep-awake power release"); // Rule #18
            }
        };
        return power;
    }

    // The coalescing timer's callback, with the thread pool's exact signature (PTP_TIMER_CALLBACK). A friend of the hub (see
    // KeepAwake.h): it clears the armed flag BEFORE it re-judges, so a registry change that lands during the read arms the next
    // evaluation instead of being swallowed by this one.
    struct KeepAwakeTimerTrampoline
    {
        // The callback.
        //   instance - the pool's callback instance (unused).
        //   context  - the hub that armed the timer.
        //   timer    - the timer (unused).
        // Never throws: Reevaluate contains its own failures.
        static VOID CALLBACK Fire(PTP_CALLBACK_INSTANCE /*instance*/, PVOID context, PTP_TIMER /*timer*/) noexcept
        {
            auto* const hub = static_cast<KeepAwakeHub*>(context);
            if (!hub)
            {
                return;
            }
            hub->_evalArmed.store(false, std::memory_order_release);
            hub->Reevaluate();
        }
    };

    KeepAwakeHub::KeepAwakeHub(KeepAwakePower power) :
        _power{ std::move(power) }
    {
    }

    KeepAwakeHub::~KeepAwakeHub()
    {
        // ⚠ Only a hub whose registry is quiet may be destroyed: an observer call already copied by a notifying thread could
        // still reach this hub after RemoveObserver returns. The app's hub is never destroyed; a test destroys its hub after the
        // registry stopped changing.
        std::shared_ptr<SessionRegistry> registry;
        uint64_t observer = 0;
        void* timer = nullptr;
        try
        {
            std::lock_guard lock{ _mtx };
            registry = _registry;
            observer = std::exchange(_registryObserver, uint64_t{ 0 });
            timer = std::exchange(_timer, nullptr);
        }
        catch (...)
        {
            LogSwallowedException(L"~KeepAwakeHub detach"); // Rule #18; recovery: the steps below run on what was read
        }
        if (registry && observer)
        {
            registry->RemoveObserver(observer); // thread-safe; no further change arms the timer
        }
        if (timer)
        {
            const auto poolTimer = static_cast<PTP_TIMER>(timer);
            ::SetThreadpoolTimer(poolTimer, nullptr, 0, 0); // drop a due time not reached yet
            ::WaitForThreadpoolTimerCallbacks(poolTimer, TRUE); // cancel a queued callback, wait for one already running
            ::CloseThreadpoolTimer(poolTimer);
        }
        try
        {
            std::lock_guard evaluation{ _evalMtx };
            if (_held.load(std::memory_order_acquire) && _power.release)
            {
                _power.release();
            }
            _held.store(false, std::memory_order_release);
        }
        catch (...)
        {
            LogSwallowedException(L"~KeepAwakeHub release"); // Rule #18; a Windows request still ends with the process
        }
    }

    KeepAwakeMode KeepAwakeHub::Mode() const noexcept
    {
        return _mode.load(std::memory_order_acquire);
    }

    bool KeepAwakeHub::Held() const noexcept
    {
        return _held.load(std::memory_order_acquire);
    }

    void KeepAwakeHub::SetMode(KeepAwakeMode mode, std::wstring_view origin) noexcept
    {
        const KeepAwakeMode before = _mode.exchange(mode, std::memory_order_acq_rel);
        if (before != mode)
        {
            try
            {
                std::wstring line{ L"[keep-awake] mode " };
                line += KeepAwakeModeToken(before);
                line += L" -> ";
                line += KeepAwakeModeToken(mode);
                if (!origin.empty())
                {
                    line += L" (from ";
                    line += origin;
                    line += L")";
                }
                line += L"\n";
                LogKeepAwake(line);
            }
            catch (...)
            {
                LogSwallowedException(L"KeepAwakeHub::SetMode log"); // Rule #18; the mode is set either way
            }
        }
        // Re-judged here, on the picking thread, so the pick's surface turns green or amber in the same click — and re-read
        // under the evaluation lock, so two picks racing on two threads still end on the mode stored last.
        Reevaluate();
    }

    void KeepAwakeHub::Attach(std::shared_ptr<SessionRegistry> registry) noexcept
    {
        if (!registry)
        {
            return;
        }
        try
        {
            {
                std::lock_guard lock{ _mtx };
                if (_registry)
                {
                    return; // once per hub: the engine's one registry (Rule #10)
                }
                _registry = registry;
                if (!_timer)
                {
                    _timer = ::CreateThreadpoolTimer(&KeepAwakeTimerTrampoline::Fire, this, nullptr);
                    if (!_timer)
                    {
                        LogKeepAwake(L"[keep-awake] CreateThreadpoolTimer failed (error " + std::to_wstring(::GetLastError()) +
                                     L"); While running is judged only when a mode is picked\n");
                    }
                }
            }
            // Outside _mtx: AddObserver takes the registry's own lock, and a notification may already call back on another
            // thread before the token is stored (it only arms the timer, which needs nothing the store guards).
            const uint64_t token = registry->AddObserver([this](const SessionInfo& /*snapshot*/, HookEvent /*cause*/) {
                // The snapshot is ignored on purpose: notifications from several threads can arrive out of order, so the
                // timer's fresh read decides (KeepAwake.h, Attach).
                _NoteFleetChanged();
            });
            std::lock_guard lock{ _mtx };
            _registryObserver = token;
        }
        catch (...)
        {
            LogSwallowedException(L"KeepAwakeHub::Attach"); // Rule #18; recovery: While running re-judges only on a pick
        }
        // A While running picked before the attach (no fleet yet) reads the fleet now that there is one.
        Reevaluate();
    }

    void KeepAwakeHub::Reevaluate() noexcept
    {
        bool tell = false;
        try
        {
            std::lock_guard evaluation{ _evalMtx };
            const KeepAwakeMode mode = _mode.load(std::memory_order_acquire);
            bool anyRunning = false;
            if (mode == KeepAwakeMode::WhileRunning)
            {
                std::shared_ptr<SessionRegistry> registry;
                {
                    std::lock_guard lock{ _mtx };
                    registry = _registry;
                }
                if (registry)
                {
                    // The SHARED lean records (PRESSURE_POINTS.md §6): only records written since anyone's last such read are
                    // copied, so this costs pointer copies on a quiet fleet — never the deep copy the per-window check made.
                    anyRunning = KeepAwakeAnyLiveRunning(registry->SharedLiveForScan());
                }
            }
            const bool want = KeepAwakeWantsHold(mode, anyRunning);
            bool held = _held.load(std::memory_order_acquire);
            if (!want)
            {
                _refusedReason.clear(); // a later want asks Windows again
                if (held)
                {
                    try
                    {
                        if (_power.release)
                        {
                            _power.release();
                        }
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"KeepAwakeHub release"); // Rule #18; shown released: nothing asks for it
                    }
                    held = false;
                    _heldReason.clear();
                    LogKeepAwake(std::wstring{ L"[keep-awake] hold off (mode " } + KeepAwakeModeToken(mode) +
                                 (mode == KeepAwakeMode::WhileRunning ? L", no session is running)\n" : L")\n"));
                }
            }
            else
            {
                const std::wstring reason = KeepAwakePowerReason(mode);
                // Asked only when something changed (no hold yet, or other words), and not again for words Windows refused in
                // this episode: While running re-judges after every burst of registry changes, and a refusal must not turn
                // into a request (and a log line) twice a second.
                if ((!held || reason != _heldReason) && reason != _refusedReason)
                {
                    bool ok = false;
                    try
                    {
                        ok = _power.hold && _power.hold(reason);
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"KeepAwakeHub hold"); // Rule #18; treated as a refusal
                        ok = false;
                    }
                    if (ok)
                    {
                        if (!held)
                        {
                            LogKeepAwake(std::wstring{ L"[keep-awake] hold on (mode " } + KeepAwakeModeToken(mode) +
                                         (mode == KeepAwakeMode::WhileRunning ? L", a session is running)\n" : L")\n"));
                        }
                        held = true;
                        _heldReason = reason;
                        _refusedReason.clear();
                    }
                    else
                    {
                        // A refused first hold shows as Armed (asked, not holding); a refused re-word keeps the older hold,
                        // which the backend still holds, so `held` stays as it was.
                        _refusedReason = reason;
                        if (!held)
                        {
                            LogKeepAwake(std::wstring{ L"[keep-awake] the hold was refused (mode " } + KeepAwakeModeToken(mode) +
                                         L"); shown as not held until the mode changes or no session runs\n");
                        }
                    }
                }
            }
            _held.store(held, std::memory_order_release);
            if (mode != _toldMode || held != _toldHeld)
            {
                _toldMode = mode;
                _toldHeld = held;
                tell = true;
            }
        }
        catch (...)
        {
            // std::system_error from a mutex, std::bad_alloc from the lean read or a string: this judgment is lost; the next
            // pick or registry change judges again.
            LogSwallowedException(L"KeepAwakeHub::Reevaluate"); // Rule #18
        }
        if (tell)
        {
            _Notify();
        }
    }

    uint64_t KeepAwakeHub::AddListener(Listener listener)
    {
        if (!listener)
        {
            return 0; // nothing to call — and 0 is the "no token" value RemoveListener ignores
        }
        std::lock_guard lock{ _mtx };
        const uint64_t token = _nextListener++;
        _listeners.emplace_back(token, std::move(listener));
        return token;
    }

    void KeepAwakeHub::RemoveListener(uint64_t token) noexcept
    {
        if (token == 0)
        {
            return;
        }
        try
        {
            std::lock_guard lock{ _mtx };
            for (auto it = _listeners.begin(); it != _listeners.end(); ++it)
            {
                if (it->first == token)
                {
                    _listeners.erase(it);
                    return;
                }
            }
        }
        catch (...)
        {
            // Only the mutex can throw (std::system_error): the entry stays, and a later call reaches a dead weak reference,
            // which the windows' listeners treat as "nothing to do".
            LogSwallowedException(L"KeepAwakeHub::RemoveListener"); // Rule #18
        }
    }

    void KeepAwakeHub::_NoteFleetChanged() noexcept
    {
        // Lock-free for the common case: Off and Always never read the fleet, and an armed evaluation already covers this change.
        if (_mode.load(std::memory_order_relaxed) != KeepAwakeMode::WhileRunning)
        {
            return;
        }
        if (_evalArmed.exchange(true, std::memory_order_acq_rel))
        {
            return;
        }
        void* timer = nullptr;
        try
        {
            std::lock_guard lock{ _mtx };
            timer = _timer;
        }
        catch (...)
        {
            LogSwallowedException(L"KeepAwakeHub::_NoteFleetChanged"); // Rule #18; recovery below: nothing armed
        }
        if (!timer)
        {
            _evalArmed.store(false, std::memory_order_release); // no timer: a later pick judges instead
            return;
        }
        // A negative due time is relative, in 100-ns units.
        ULARGE_INTEGER due{};
        due.QuadPart = static_cast<ULONGLONG>(-static_cast<LONGLONG>(kKeepAwakeCoalesceMs) * 10'000LL);
        FILETIME dueTime{};
        dueTime.dwLowDateTime = due.LowPart;
        dueTime.dwHighDateTime = due.HighPart;
        ::SetThreadpoolTimer(static_cast<PTP_TIMER>(timer), &dueTime, 0, 0);
    }

    void KeepAwakeHub::_Notify() noexcept
    {
        std::vector<Listener> listeners;
        try
        {
            // Copied under the lock and called outside it: a listener may add or remove listeners.
            std::lock_guard lock{ _mtx };
            listeners.reserve(_listeners.size());
            for (const auto& entry : _listeners)
            {
                listeners.push_back(entry.second);
            }
        }
        catch (...)
        {
            LogSwallowedException(L"KeepAwakeHub::_Notify copy"); // Rule #18; the listeners copied so far are still told
        }
        for (const auto& listener : listeners)
        {
            try
            {
                listener();
            }
            catch (...)
            {
                // One window's failing hop (a dispatcher going away) must not cost the other windows their repaint.
                LogSwallowedException(L"KeepAwakeHub listener"); // Rule #18
            }
        }
    }

    KeepAwakeHub& SharedKeepAwake()
    {
        // Leaked on purpose: the hub lives as long as the process (its power request ends with it), and a destructor at exit
        // could race a timer callback on a pool thread. A function-local static: created once, thread-safe.
        static KeepAwakeHub* const hub = new KeepAwakeHub(MakeWindowsKeepAwakePower());
        return *hub;
    }
}
