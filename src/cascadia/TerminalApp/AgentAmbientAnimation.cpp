// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the ambient animations (AgentAmbientAnimation.h has the design: why composition, why the
// three paths, why every loop begins and ends on its still value, why one compositor per thread). This file is
// the whole implementation, and the ONE translation unit that includes the full Windows.UI.Composition
// projection:
//   * AgentAmbientThread                     — the per-UI-thread state (cached compositor, blink clock);
//   * AgentCompositorOf / AgentMakeScalarLoop — the cached compositor lookup and the linear forever-loop builder;
//   * AgentOpacityLoop                       — one XAML element's Opacity, through UIElement::StartAnimation;
//   * AgentMakeScalarRun / AgentOpacityRun   — the same recipe and the same path, played once (the light on the side
//                                              panel's card after a tab change);
//   * AgentMakeCacheWarmGlow                 — the spark crown's glow breath, the one recipe of the tab's and the
//                                              side-panel card's crowns;
//   * AgentTitlePulse / AgentSetTitlePulse   — a title fading in and out while the AI writes a new one for it;
//   * AgentDotsPulse                         — the three staggered dot loops of an unsent-draft cluster;
//   * AgentLockstepBlink                     — the flash ring's blink, every ring following ONE shared clock;
//   * AgentEmberSparks                       — the spark crown's rising embers, as composition visuals;
//   * AgentSweepBar                          — the AI search strip's sweeping light, as composition visuals;
//   * AgentWorkingIndicator                  — that light plus the strip's breathing dot, behind one switch;
//   * AgentOrbitLight                        — the AI toggle's light orbiting its outline (two trimmed strokes whose
//                                              TrimOffset slides), as composition visuals;
//   * AgentAiToggleSignal                    — that orbit, the toggle's "done" outline blinking on the flash rings' clock,
//                                              and the letters' ink, behind one switch.
#include "pch.h"
#include "AgentAmbientAnimation.h"

#include "AgentStatusColors.h" // AgentAnimationsEnabled — Windows' "Animation effects", which the title pulse honors
#include "AgentCatchLog.h" // AgentLogCaughtException / AppendStateLog — Rule #18 forensics for the swallowing sites

#include <exception> // std::exception_ptr — "try every element, rethrow the first failure"
#include <utility> // std::exchange — hand over a blink's hold on the clock exactly once

#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>

namespace winrt::TerminalApp::implementation
{
    // The per-UI-thread state (declared in the header). Created by CurrentAmbientThread() on the thread's first
    // use, never freed; the composition members are touched on that thread only.
    struct AgentAmbientThread
    {
        // The owning thread, and its DispatcherQueue (null if the thread has none). Both are written once, when
        // the state is created, and never change, so another thread may read them: an AgentLockstepBlink
        // destroyed off this thread compares the id and posts its clock release to the queue.
        DWORD threadId{ 0 };
        winrt::Windows::System::DispatcherQueue queue{ nullptr };
        // XAML's compositor of this thread, taken from the first anchor that asks (AgentCompositorOf) and kept
        // for the life of the process: the thread's XAML core lives as long as App's WindowsXamlManager.
        winrt::Windows::UI::Composition::Compositor compositor{ nullptr };
        // The lockstep blink clock (AgentLockstepBlink), built on the thread's first blink:
        //   blinkClock  - the property set whose scalar "Opacity" every blinking element follows;
        //   blinkLoop   - the key-frame loop that animates that scalar (on, then off, forever);
        //   blinkFollow - the expression the elements run ("clock.Opacity", Target "Opacity"); one object for
        //                 every element, since Composition copies an animation when it starts it;
        //   blinkUsers  - how many blinks follow the clock now; the loop runs only while it is above 0.
        winrt::Windows::UI::Composition::CompositionPropertySet blinkClock{ nullptr };
        winrt::Windows::UI::Composition::ScalarKeyFrameAnimation blinkLoop{ nullptr };
        winrt::Windows::UI::Composition::ExpressionAnimation blinkFollow{ nullptr };
        size_t blinkUsers{ 0 };
    };
}

namespace
{
    namespace WUC = winrt::Windows::UI::Composition;
    using winrt::TerminalApp::implementation::AgentAmbientThread;

    // The spark crown's embers: the places and sizes of the XAML ellipses they replace (TabHeaderControl.xaml,
    // the 18x18 sparks canvas), unchanged so the crown looks exactly as before.
    constexpr std::array<winrt::TerminalApp::implementation::AgentEmberSpec, 3> kEmbers{ {
        { 3.8f, 2.8f, 2.4f },
        { 7.6f, 1.6f, 2.8f },
        { 11.8f, 2.8f, 2.4f },
    } };
    // The host canvas's side, in DIPs: the container visual is given the canvas's size.
    constexpr float kEmberHostSide = 18.0f;
    // One ember cycle (rise + fade), and each ember's one-time delay: the storyboard's 1150 ms and
    // 0 / 380 / 760 ms stagger. XAML has no negative delay, so the first cycle ramps in one by one and every
    // later cycle is evenly phased — the same as before.
    constexpr std::chrono::milliseconds kEmberCycle{ 1150 };
    constexpr std::array<std::chrono::milliseconds, 3> kEmberStagger{ std::chrono::milliseconds{ 0 },
                                                                      std::chrono::milliseconds{ 380 },
                                                                      std::chrono::milliseconds{ 760 } };
    // The rise, relative to an ember's resting top: +1.4 DIP (just below its spot) to -1.6 DIP (above it), a
    // 3 DIP climb. The highest ember rests at 1.6, so the top of its arc lands at 0 — flush with the 18 DIP
    // cell; anything higher is clipped by the tab header (the trap that once squared the flash ring).
    constexpr float kEmberRiseFrom = 1.4f;
    constexpr float kEmberRiseTo = -1.6f;

    // The name of the blink clock's scalar: the clock's property set holds it, its loop animates it, and the
    // elements' expression reads it as "clock.<name>". One constant, so those three can never drift apart.
    constexpr wchar_t kBlinkClockProperty[] = L"Opacity";
    // The blink's edges: each takes this share of the cycle (0.05%, i.e. 0.6 ms of the 1200 ms cycle) — shorter
    // than one display frame, so the blink reads as the hard on / off of the Visibility timer it replaces, while
    // the key frames still rise strictly (Composition needs increasing progress values).
    constexpr float kBlinkEdge = 0.0005f;

    // The calling thread's AgentAmbientThread, created on first use. Heap-allocated and DELIBERATELY LEAKED (one
    // small struct per UI thread, alive for the process) — the AgentTipHelpers idiom: a plain thread_local object
    // would release its composition objects in a CRT thread-exit destructor, possibly after the thread's XAML
    // core is gone (a shutdown-crash class), and a never-freed state is also what lets an AgentLockstepBlink
    // destroyed on another thread post a release that runs later. Throws only if the allocation does.
    AgentAmbientThread& CurrentAmbientThread()
    {
        static thread_local AgentAmbientThread* state = [] {
            auto* created = new AgentAmbientThread{};
            created->threadId = ::GetCurrentThreadId();
            // The UI thread has one (App creates its XAML on a DispatcherQueue thread); null elsewhere, which
            // only matters to a blink destroyed off-thread (its release then has nowhere to go — logged there).
            created->queue = winrt::Windows::System::DispatcherQueue::GetForCurrentThread();
            return created;
        }();
        return *state;
    }

    // The thread's compositor for an owner that holds its anchor WEAKLY: the cached one when the thread already
    // has it (no element touched), else the anchor's (AgentCompositorOf, which then caches it).
    // Parameters:
    //   anchor - the owner's weak anchor.
    //   owner  - the owner's name, for the error text.
    // Returns: the compositor.
    // Throws winrt::hresult_error E_ABORT when the anchor is gone and nothing is cached (an owner torn down before
    // its first start: there is no compositor to build from), or whatever AgentCompositorOf throws.
    WUC::Compositor CompositorForWeakAnchor(const winrt::weak_ref<winrt::Windows::UI::Xaml::UIElement>& anchor, const wchar_t* owner)
    {
        if (const auto& cached = CurrentAmbientThread().compositor)
        {
            return cached;
        }
        const auto strong = anchor.get();
        if (!strong)
        {
            // Thrown like every other refusal, so the owner logs it and keeps its "not running" state.
            throw winrt::hresult_error(E_ABORT, winrt::hstring{ std::wstring{ owner } + L": the anchor element is gone" });
        }
        return winrt::TerminalApp::implementation::AgentCompositorOf(strong);
    }

    // Build the thread's blink clock if it does not exist yet: the property set, its loop, and the expression the
    // elements run. The members are assigned only once all three exist, so a refusal part-way leaves the thread
    // without a clock and the next start retries the whole build.
    // Parameters:
    //   thread     - the calling thread's state.
    //   compositor - that thread's compositor.
    // Throws winrt::hresult_error when Composition refuses.
    void EnsureBlinkClock(AgentAmbientThread& thread, const WUC::Compositor& compositor)
    {
        if (thread.blinkFollow)
        {
            return;
        }
        auto clock = compositor.CreatePropertySet();
        // 1 at rest: an element that still follows a stopped clock (a blink torn down without its Stop) shows
        // steadily instead of vanishing.
        clock.InsertScalar(kBlinkClockProperty, 1.0f);
        // On for the first half of the cycle, off for the second, ending where it began (on) so the cycles join
        // without a seam. The edges are kBlinkEdge wide (see there): a step to the eye.
        auto loop = winrt::TerminalApp::implementation::AgentMakeScalarLoop(compositor,
                                                                            { { 0.0f, 1.0f },
                                                                              { 0.5f - kBlinkEdge, 1.0f },
                                                                              { 0.5f, 0.0f },
                                                                              { 1.0f - kBlinkEdge, 0.0f },
                                                                              { 1.0f, 1.0f } },
                                                                            winrt::TerminalApp::implementation::kAgentBlinkHalfPeriod * 2,
                                                                            std::chrono::milliseconds{ 0 },
                                                                            nullptr);
        // The elements' side: their Opacity equals the clock's scalar on every compositor frame. "clock" is the
        // reference parameter's name inside the expression; the property name is the constant above.
        auto follow = compositor.CreateExpressionAnimation(winrt::hstring{ std::wstring{ L"clock." } + kBlinkClockProperty });
        follow.SetReferenceParameter(L"clock", clock);
        follow.Target(L"Opacity");
        thread.blinkClock = std::move(clock);
        thread.blinkLoop = std::move(loop);
        thread.blinkFollow = std::move(follow);
    }

    // Count one more follower of the thread's blink clock. The first follower of a burst (re)starts the loop at the
    // START of its cycle — the "on" half — so the first ring of a burst shows at once, as the timer it replaces did
    // (its fresh burst began on "on").
    // Parameters: thread - the calling thread's state; its clock is built.
    // Throws winrt::hresult_error when Composition refuses the start; nothing is counted then.
    void AcquireBlinkClock(AgentAmbientThread& thread)
    {
        if (thread.blinkUsers == 0)
        {
            thread.blinkClock.StartAnimation(kBlinkClockProperty, thread.blinkLoop);
        }
        ++thread.blinkUsers;
    }

    // Count one follower less. The last one stops the loop (the scalar lands on the loop's final key frame, 1), so
    // an idle fleet leaves the compositor nothing to animate. On the owning UI thread only.
    // Parameters: thread - the state whose clock is released.
    // Never throws: a refused stop is logged (Rule #18); the loop then keeps running until the next burst restarts
    // it — compositor work for nothing, but never a wrong pixel.
    void ReleaseBlinkClock(AgentAmbientThread& thread) noexcept
    {
        if (thread.blinkUsers == 0)
        {
            return; // never below zero (a release with no matching acquire would otherwise wrap around)
        }
        if (--thread.blinkUsers != 0)
        {
            return; // other rings still follow the clock
        }
        try
        {
            thread.blinkClock.StopAnimation(kBlinkClockProperty);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentLockstepBlink clock stop");
        }
    }
}

namespace winrt::TerminalApp::implementation
{
    WUC::Compositor AgentCompositorOf(const winrt::Windows::UI::Xaml::UIElement& anchor)
    {
        auto& thread = CurrentAmbientThread();
        if (!thread.compositor)
        {
            // The FIRST request of this thread: the anchor's hand-out visual is the documented way to XAML's
            // compositor under Islands. Cached, so this anchor is the only element of the thread that ever gets a
            // hand-out visual (each one forces a composition node on its element for life, and the per-frame
            // walk visits every node — UI_THREAD.md §10h). Assigned only after the call succeeds, so a refusal
            // caches nothing.
            thread.compositor = winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(anchor).Compositor();
        }
        return thread.compositor;
    }

    WUC::ScalarKeyFrameAnimation AgentMakeScalarLoop(const WUC::Compositor& compositor,
                                                     const std::vector<AgentLoopKeyFrame>& keyFrames,
                                                     std::chrono::milliseconds cycle,
                                                     std::chrono::milliseconds delay,
                                                     const wchar_t* target)
    {
        auto animation = compositor.CreateScalarKeyFrameAnimation();
        // LINEAR, like the XAML DoubleAnimations these loops replace: a composition key frame inserted
        // without an easing function eases, which would change the look. One easing object serves all.
        const auto linear = compositor.CreateLinearEasingFunction();
        for (const auto& frame : keyFrames)
        {
            animation.InsertKeyFrame(frame.progress, frame.value, linear);
        }
        animation.Duration(cycle);
        animation.IterationBehavior(WUC::AnimationIterationBehavior::Forever);
        if (delay.count() > 0)
        {
            animation.DelayTime(delay);
        }
        // Stated, not left to the defaults: these two are what make a delayed dot stay on its still value
        // until its turn, and a stopped loop land on its last key frame (the still value).
        animation.DelayBehavior(WUC::AnimationDelayBehavior::SetInitialValueAfterDelay);
        animation.StopBehavior(WUC::AnimationStopBehavior::SetToFinalValue);
        if (target != nullptr && *target != L'\0')
        {
            animation.Target(target);
        }
        return animation;
    }

    WUC::ScalarKeyFrameAnimation AgentMakeScalarRun(const WUC::Compositor& compositor,
                                                    const std::vector<AgentLoopKeyFrame>& keyFrames,
                                                    std::chrono::milliseconds duration,
                                                    const wchar_t* target)
    {
        // The loop's recipe (linear, landing on its last key frame), with the repeat taken off it.
        auto animation = AgentMakeScalarLoop(compositor, keyFrames, duration, std::chrono::milliseconds{ 0 }, target);
        animation.IterationBehavior(WUC::AnimationIterationBehavior::Count);
        animation.IterationCount(1);
        return animation;
    }

    AgentOpacityLoop::AgentOpacityLoop(const winrt::Windows::UI::Xaml::UIElement& anchor,
                                       winrt::Windows::UI::Xaml::UIElement element,
                                       std::vector<AgentLoopKeyFrame> keyFrames,
                                       std::chrono::milliseconds cycle,
                                       std::chrono::milliseconds delay) :
        _anchor{ anchor ? winrt::make_weak(anchor) : winrt::weak_ref<winrt::Windows::UI::Xaml::UIElement>{} },
        _element{ std::move(element) },
        _keyFrames{ std::move(keyFrames) },
        _cycle{ cycle },
        _delay{ delay }
    {
    }

    void AgentOpacityLoop::Start()
    {
        if (!_element)
        {
            return; // inert
        }
        if (!_animation)
        {
            // Built on the FIRST start only: most indicators never run (a cold cache, no draft), so a header or
            // card that never animates allocates nothing. The thread's cached compositor serves when it exists;
            // only the thread's first animation asks its anchor (see CompositorForWeakAnchor).
            _animation = AgentMakeScalarLoop(CompositorForWeakAnchor(_anchor, L"AgentOpacityLoop"), _keyFrames, _cycle, _delay, L"Opacity");
        }
        // XAML's own composition path: it marks the element as opacity-animating (so an element whose static
        // Opacity is 0 is still rendered) and adds no per-frame UI-thread work (no listener on Opacity).
        _element.StartAnimation(_animation);
    }

    void AgentOpacityLoop::Stop()
    {
        if (!_element || !_animation)
        {
            return; // inert, or never started: nothing runs
        }
        // StopBehavior SetToFinalValue lands the element on the loop's last key frame — its still Opacity —
        // and XAML then writes that same value back into UIElement.Opacity (no change). A loop that already
        // ended (XAML cancelled it, or Stop ran twice) answers S_FALSE, which is not an error.
        _element.StopAnimation(_animation);
    }

    AgentOpacityRun::AgentOpacityRun(const winrt::Windows::UI::Xaml::UIElement& anchor,
                                     winrt::Windows::UI::Xaml::UIElement element,
                                     std::vector<AgentLoopKeyFrame> keyFrames,
                                     std::chrono::milliseconds duration) :
        _anchor{ anchor ? winrt::make_weak(anchor) : winrt::weak_ref<winrt::Windows::UI::Xaml::UIElement>{} },
        _element{ std::move(element) },
        _keyFrames{ std::move(keyFrames) },
        _duration{ duration }
    {
    }

    void AgentOpacityRun::Start()
    {
        if (!_element)
        {
            return; // inert
        }
        if (!_animation)
        {
            _animation = AgentMakeScalarRun(CompositorForWeakAnchor(_anchor, L"AgentOpacityRun"), _keyFrames, _duration, L"Opacity");
        }
        // XAML keeps drawing an element whose still Opacity is 0 while its Opacity is animated (AgentOpacityLoop::Start), which
        // is what lets an overlay rest invisible and be seen only while it plays.
        _element.StartAnimation(_animation);
    }

    void AgentOpacityRun::Stop()
    {
        if (!_element || !_animation)
        {
            return; // inert, or never started: nothing plays
        }
        _element.StopAnimation(_animation); // S_FALSE, not an error, once the play is over
    }

    AgentOpacityLoop AgentMakeCacheWarmGlow(const winrt::Windows::UI::Xaml::UIElement& anchor, winrt::Windows::UI::Xaml::UIElement glow)
    {
        // The shared constants (AgentAmbientAnimation.h), copied into the loop's own key-frame list: the loop keeps
        // them until its first Start() builds the composition animation. No delay — the crown breathes from its first
        // frame, as the storyboard it replaces did.
        return AgentOpacityLoop{ anchor,
                                 std::move(glow),
                                 std::vector<AgentLoopKeyFrame>(kAgentCacheWarmGlowKeyFrames.begin(), kAgentCacheWarmGlowKeyFrames.end()),
                                 kAgentCacheWarmGlowCycle,
                                 std::chrono::milliseconds{ 0 } };
    }

    std::shared_ptr<AgentTitlePulse> AgentTitlePulse::Create(const winrt::Windows::UI::Xaml::UIElement& anchor, winrt::Windows::UI::Xaml::FrameworkElement title)
    {
        std::shared_ptr<AgentTitlePulse> self{ new AgentTitlePulse{} };
        self->_loop = AgentOpacityLoop{ anchor,
                                        title,
                                        std::vector<AgentLoopKeyFrame>(kAgentTitlePulseKeyFrames.begin(), kAgentTitlePulseKeyFrames.end()),
                                        kAgentTitlePulseCycle,
                                        std::chrono::milliseconds{ 0 } };
        self->_title = std::move(title);
        // Read BEFORE the handlers below exist. An element's first Loaded handler, added while it is on screen already — the usual
        // case here, a tab or a card the user just clicked — turns XAML's IsLoaded to FALSE until the element leaves the tree and
        // comes back, and a pulse that asked then would never start (tools/xaml-title-pulse-probe).
        self->_inTree = self->_title.IsLoaded();
        // Weakly: the title owns these handlers, and the pulse owns the title (see the class).
        const std::weak_ptr<AgentTitlePulse> weak{ self };
        self->_loadedToken = self->_title.Loaded([weak](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::RoutedEventArgs&) {
            if (const auto pulse = weak.lock())
            {
                // A loop still marked as running here means the title left the tree and came back within one tick (a card's title
                // changes its parent when the first tag or the pin arrives), and XAML may have dropped the animation on the way:
                // it is started afresh.
                pulse->_inTree = true;
                pulse->_running = false;
                pulse->_Apply();
            }
        });
        self->_unloadedToken = self->_title.Unloaded([weak](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::RoutedEventArgs&) {
            if (const auto pulse = weak.lock())
            {
                // The live answer, not the event: XAML can raise a stale Unloaded after the next Loaded (a tab move), and by then
                // IsLoaded says true again.
                pulse->_inTree = pulse->_title.IsLoaded();
                pulse->_Apply();
            }
        });
        self->_Apply();
        return self;
    }

    void AgentTitlePulse::Stop() noexcept
    {
        if (_stopped)
        {
            return;
        }
        _stopped = true;
        _Apply(); // lands the title on its still Opacity 1.0
        try
        {
            _title.Loaded(_loadedToken);
            _title.Unloaded(_unloadedToken);
        }
        catch (...)
        {
            // Rule #18. Recovery: the handlers stay on the element and do nothing (the pulse is stopped, then gone).
            ::Agentmaster::AgentLogCaughtException(L"title pulse: detach");
        }
    }

    void AgentTitlePulse::_Apply() noexcept
    {
        try
        {
            const bool live = !_stopped && _inTree;
            const bool pulse = live && AgentAnimationsEnabled();
            if (pulse != _running)
            {
                if (pulse)
                {
                    _loop.Start();
                }
                else
                {
                    _loop.Stop(); // lands on the still 1.0
                }
                _running = pulse;
            }
            if (!_running)
            {
                // Only while no loop runs: a static Opacity set would cancel it. Off the tree or stopped = the title at rest;
                // on screen without a loop = Windows' animations are off, and the title stands dimmed instead of moving.
                const double still = live ? kAgentTitlePulseStillOpacity : 1.0;
                if (_title.Opacity() != still)
                {
                    _title.Opacity(still);
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: `_running` keeps its old value, so the next Loaded / Unloaded / Stop retries the change; until
            // then the title keeps the look it has.
            ::Agentmaster::AgentLogCaughtException(L"title pulse");
        }
    }

    void AgentSetTitlePulse(std::shared_ptr<AgentTitlePulse>& pulse, const winrt::Windows::UI::Xaml::UIElement& anchor, const winrt::Windows::UI::Xaml::FrameworkElement& title, bool writing) noexcept
    {
        try
        {
            if (writing == static_cast<bool>(pulse))
            {
                return; // the common re-assert
            }
            if (!writing)
            {
                pulse->Stop();
                pulse.reset();
            }
            else if (title)
            {
                pulse = AgentTitlePulse::Create(anchor, title);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentSetTitlePulse"); // Rule #18. Recovery: the title stands still
        }
    }

    AgentDotsPulse::AgentDotsPulse(const winrt::Windows::UI::Xaml::UIElement& anchor, const std::array<winrt::Windows::UI::Xaml::UIElement, 3>& dots)
    {
        for (size_t i = 0; i < _dots.size(); ++i)
        {
            // 1.0 -> 0.3 -> 1.0: the storyboard's 0.3 <-> 1.0 wave, begun and ended on the still 1.0.
            _dots[i] = AgentOpacityLoop{ anchor,
                                         dots[i],
                                         { { 0.0f, 1.0f }, { 0.5f, 0.3f }, { 1.0f, 1.0f } },
                                         kAgentDotsPulseCycle,
                                         kAgentDotsPulseStagger * static_cast<int64_t>(i) };
        }
    }

    void AgentDotsPulse::Start()
    {
        // Try EVERY dot, then rethrow the first failure: one torn-down dot must not leave its neighbors
        // un-started, and the owner still learns that the start did not fully succeed.
        std::exception_ptr first;
        for (auto& dot : _dots)
        {
            try
            {
                dot.Start();
            }
            catch (...)
            {
                if (!first)
                {
                    first = std::current_exception();
                }
            }
        }
        if (first)
        {
            std::rethrow_exception(first);
        }
    }

    void AgentDotsPulse::Stop()
    {
        // The same "try every dot, rethrow the first failure" rule: a dot left pulsing behind a failed
        // neighbor would keep the compositor busy for nothing.
        std::exception_ptr first;
        for (auto& dot : _dots)
        {
            try
            {
                dot.Stop();
            }
            catch (...)
            {
                if (!first)
                {
                    first = std::current_exception();
                }
            }
        }
        if (first)
        {
            std::rethrow_exception(first);
        }
    }

    AgentLockstepBlink::AgentLockstepBlink(const winrt::Windows::UI::Xaml::UIElement& anchor, winrt::Windows::UI::Xaml::UIElement element) :
        _anchor{ anchor ? winrt::make_weak(anchor) : winrt::weak_ref<winrt::Windows::UI::Xaml::UIElement>{} },
        _element{ std::move(element) }
    {
    }

    AgentLockstepBlink::~AgentLockstepBlink()
    {
        // Normally a no-op: the owner's Unloaded / flag change already ran Stop(). This is the belt for an owner
        // destroyed while its ring still blinked (see the declaration). The element is NOT touched — it is being
        // torn down with its owner, possibly on another thread.
        _ReleaseClock();
    }

    AgentLockstepBlink::AgentLockstepBlink(AgentLockstepBlink&& other) noexcept :
        _anchor{ std::move(other._anchor) },
        _element{ std::move(other._element) },
        _clockOwner{ std::exchange(other._clockOwner, nullptr) }
    {
    }

    AgentLockstepBlink& AgentLockstepBlink::operator=(AgentLockstepBlink&& other) noexcept
    {
        if (this != &other)
        {
            // A blink overwritten while it held the clock would otherwise leave one follower counted forever.
            _ReleaseClock();
            _anchor = std::move(other._anchor);
            _element = std::move(other._element);
            _clockOwner = std::exchange(other._clockOwner, nullptr);
        }
        return *this;
    }

    void AgentLockstepBlink::Start()
    {
        if (!_element)
        {
            return; // inert
        }
        auto& thread = CurrentAmbientThread();
        if (!thread.blinkFollow)
        {
            // The thread's first blink: build its clock. Throws before anything is counted.
            EnsureBlinkClock(thread, CompositorForWeakAnchor(_anchor, L"AgentLockstepBlink"));
        }
        // Join the clock once per Start/Stop pair: a restart of a running blink must not count it twice (one
        // Stop() would then leave the clock running for no one).
        const bool joining = (_clockOwner == nullptr);
        if (joining)
        {
            AcquireBlinkClock(thread);
            _clockOwner = &thread;
        }
        try
        {
            // XAML's own composition path, as for AgentOpacityLoop: the element is marked opacity-animating and
            // gets no per-frame UI-thread work. A running blink hands over to this start (same Target), so a
            // restart does not jump: the expression reads the same clock either way.
            _element.StartAnimation(thread.blinkFollow);
        }
        catch (...)
        {
            if (joining)
            {
                // The element follows nothing: do not keep the clock running for it. A restart that failed keeps
                // its earlier hold — the element may still follow from that earlier start.
                _ReleaseClock();
            }
            throw;
        }
    }

    void AgentLockstepBlink::Stop()
    {
        if (!_element || _clockOwner == nullptr)
        {
            return; // inert, or not blinking
        }
        std::exception_ptr failure;
        try
        {
            // A STATIC set of the still value ends the expression: XAML cancels a running facade animation when its
            // property is set, and pushes no value back (CUIElement::OnSetLocalOpacity -> CancelSingleAnimation;
            // in the WinUI source this holds even for an unchanged value). Deliberately NOT
            // UIElement::StopAnimation: an expression has no stop behavior, and XAML would write the clock's value
            // of that moment (0 in the "off" half) into UIElement.Opacity, leaving an element that is invisible
            // whenever it later shows without a blink.
            _element.Opacity(1.0);
        }
        catch (...)
        {
            failure = std::current_exception();
        }
        // Released even when the set failed: a torn-down element follows nothing any more, and a clock held for it
        // would keep the compositor animating for no one.
        _ReleaseClock();
        if (failure)
        {
            std::rethrow_exception(failure);
        }
    }

    void AgentLockstepBlink::_ReleaseClock() noexcept
    {
        // Taken out first, so the hold is given up exactly once whatever happens below.
        auto* const owner = std::exchange(_clockOwner, nullptr);
        if (owner == nullptr)
        {
            return;
        }
        if (owner->threadId == ::GetCurrentThreadId())
        {
            ReleaseBlinkClock(*owner);
            return;
        }
        // Another thread (an owner destroyed off its UI thread): the clock's composition objects belong to the UI
        // thread, so the release is posted there. `owner` is never freed, so the posted call may outlive this
        // object. threadId / queue are read-only after creation, so reading them here is safe.
        try
        {
            if (!owner->queue || !owner->queue.TryEnqueue([owner]() noexcept { ReleaseBlinkClock(*owner); }))
            {
                // No queue, or it is shut down (the app is exiting): the clock goes with the process.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[anim] blink clock release not posted: the UI thread's queue is gone\n");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentLockstepBlink clock release (post)");
        }
    }

    AgentEmberSparks::AgentEmberSparks(winrt::Windows::UI::Xaml::UIElement host) :
        _host{ std::move(host) }
    {
    }

    void AgentEmberSparks::SetColor(const winrt::Windows::UI::Color& color) noexcept
    {
        try
        {
            _color = color;
            if (_brush)
            {
                // One write recolors all three embers: they share this brush.
                _brush.Color(color);
            }
        }
        catch (...)
        {
            // The embers keep their previous color; the next brush change retries (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"AgentEmberSparks::SetColor");
        }
    }

    void AgentEmberSparks::_Build()
    {
        // The thread's cached compositor; the host is asked only by the thread's first animation.
        const auto compositor = AgentCompositorOf(_host);
        auto brush = compositor.CreateColorBrush(_color);
        auto container = compositor.CreateContainerVisual();
        container.Size({ kEmberHostSide, kEmberHostSide });

        std::array<WUC::ShapeVisual, 3> embers{ nullptr, nullptr, nullptr };
        std::array<WUC::ScalarKeyFrameAnimation, 3> fades{ nullptr, nullptr, nullptr };
        std::array<WUC::ScalarKeyFrameAnimation, 3> rises{ nullptr, nullptr, nullptr };
        for (size_t i = 0; i < kEmbers.size(); ++i)
        {
            const auto& spec = kEmbers[i];
            const float radius = spec.diameter / 2.0f;

            // An ellipse shape in a visual of exactly its size, placed at the XAML ellipse's Canvas spot.
            auto geometry = compositor.CreateEllipseGeometry();
            geometry.Center({ radius, radius });
            geometry.Radius({ radius, radius });
            auto shape = compositor.CreateSpriteShape(geometry);
            shape.FillBrush(brush);
            auto ember = compositor.CreateShapeVisual();
            ember.Size({ spec.diameter, spec.diameter });
            ember.Shapes().Append(shape);
            ember.Offset({ spec.left, spec.top, 0.0f });
            // Hidden at rest: it shows only while its fade loop runs (the XAML ellipse's base Opacity="0").
            ember.Opacity(0.0f);
            container.Children().InsertAtTop(ember);
            embers[i] = ember;

            // Fade: in fast over the first quarter (an ember appears already glowing), out over the rest. It
            // begins and ends on 0, so a stopped ember lands hidden.
            fades[i] = AgentMakeScalarLoop(compositor, { { 0.0f, 0.0f }, { 0.25f, 1.0f }, { 1.0f, 0.0f } }, kEmberCycle, kEmberStagger[i], nullptr);
            // Rise: restarts at the bottom of its arc every cycle (no reverse) — a spark climbs, it does not
            // sail back down.
            rises[i] = AgentMakeScalarLoop(compositor, { { 0.0f, spec.top + kEmberRiseFrom }, { 1.0f, spec.top + kEmberRiseTo } }, kEmberCycle, kEmberStagger[i], nullptr);
        }

        // Attach last, and keep the pieces only once everything is built: a refusal part-way leaves this
        // object unbuilt, so the next Start() retries the whole build instead of using half of one.
        winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(_host, container);
        _attached = true;
        _brush = std::move(brush);
        _container = std::move(container);
        _embers = std::move(embers);
        _fades = std::move(fades);
        _rises = std::move(rises);
    }

    void AgentEmberSparks::Start()
    {
        if (!_host)
        {
            return; // inert
        }
        if (!_container)
        {
            _Build(); // the first warm moment of this tab: build its embers now, never before (it attaches the container)
        }
        else if (!_attached)
        {
            // Agentmaster (UI_THREAD.md §20g, item 7 — the owner's pick "Trim the known + census the build"): a crown that
            // stopped detached its container (see Stop); a new warm moment hangs the SAME container back on the host —
            // nothing is rebuilt, and its color is current (SetColor writes the shared brush either way).
            winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(_host, _container);
            _attached = true;
        }
        for (size_t i = 0; i < _embers.size(); ++i)
        {
            // Visual animations on visuals XAML does not know about: no UI-thread work per frame.
            _embers[i].StartAnimation(L"Opacity", _fades[i]);
            _embers[i].StartAnimation(L"Offset.Y", _rises[i]);
        }
    }

    void AgentEmberSparks::Stop()
    {
        if (!_container)
        {
            return; // never built: nothing runs
        }
        for (size_t i = 0; i < _embers.size(); ++i)
        {
            auto& ember = _embers[i];
            ember.StopAnimation(L"Opacity");
            ember.StopAnimation(L"Offset.Y");
            // Our own visuals, so the resting state is set outright rather than trusted to the stop
            // behavior: hidden, back on its Canvas spot (a direct set also detaches anything still bound).
            ember.Opacity(0.0f);
            ember.Offset({ kEmbers[i].left, kEmbers[i].top, 0.0f });
        }
        // Agentmaster (UI_THREAD.md §20g, item 7): a still crown takes its container OFF the host. A hosted child visual
        // makes XAML's frame walk visit the host's composition node and iterate its child visuals on EVERY frame of the
        // window, and a crown that was warm once kept its container for the rest of the run — warm or not, on every tab
        // and side-panel card that ever had a warm cache. The still crown shows nothing of its embers anyway (all hidden);
        // the next Start() hangs the same container back. Last, so a refusal above leaves it attached and the caller's
        // retry stops it again whole.
        if (_attached)
        {
            winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(_host, nullptr);
            _attached = false;
        }
    }

    AgentSweepBar::AgentSweepBar(winrt::Windows::UI::Xaml::UIElement host) :
        _host{ std::move(host) }
    {
    }

    void AgentSweepBar::SetColor(const winrt::Windows::UI::Color& color) noexcept
    {
        try
        {
            _color = color;
            if (_stopPeak)
            {
                // The ends are the SAME color at alpha 0, not "transparent black": a gradient from #00000000 would pass
                // through a gray, darkening the light's soft ends.
                const winrt::Windows::UI::Color clear{ 0, color.R, color.G, color.B };
                _stopLeft.Color(clear);
                _stopPeak.Color(color);
                _stopRight.Color(clear);
            }
        }
        catch (...)
        {
            // The light keeps its previous color; the next SetColor retries (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"AgentSweepBar::SetColor");
        }
    }

    void AgentSweepBar::SetWidth(float width) noexcept
    {
        try
        {
            // `!(width > 0)` also catches NaN, which a comparison with 0 alone would let through to Composition.
            _width = !(width > 0.0f) ? 0.0f : width;
            if (_container)
            {
                // The clip is the container's own bounds (a zero InsetClip), so its size IS where the light may draw.
                _container.Size({ _width, kAgentSweepBarHeight });
                _light.Size({ _width * kAgentSweepBarLightShare, kAgentSweepBarHeight });
                // The offset expression reads this scalar on every frame it runs, so a light that travels now follows the
                // new width at once, from where it is (no restart).
                _travel.InsertScalar(L"Width", _width);
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentSweepBar::SetWidth");
        }
    }

    void AgentSweepBar::_Build()
    {
        // The thread's cached compositor; the host is asked only by the thread's first animation.
        const auto compositor = AgentCompositorOf(_host);
        const winrt::Windows::UI::Color clear{ 0, _color.R, _color.G, _color.B };

        // The light's paint: clear -> the color -> clear across the LIGHT's own width (the brush maps its points relative to
        // the sprite it paints, the default mapping), so its two ends fade out.
        auto stopLeft = compositor.CreateColorGradientStop(0.0f, clear);
        auto stopPeak = compositor.CreateColorGradientStop(0.5f, _color);
        auto stopRight = compositor.CreateColorGradientStop(1.0f, clear);
        auto brush = compositor.CreateLinearGradientBrush();
        brush.StartPoint({ 0.0f, 0.0f });
        brush.EndPoint({ 1.0f, 0.0f });
        brush.ColorStops().Append(stopLeft);
        brush.ColorStops().Append(stopPeak);
        brush.ColorStops().Append(stopRight);

        auto light = compositor.CreateSpriteVisual();
        light.Brush(brush);
        light.Size({ _width * kAgentSweepBarLightShare, kAgentSweepBarHeight });

        // The container is the host's area: sized to it, clipped to it (the light enters from beyond the left end and leaves
        // beyond the right one, and must never draw over what lies next to the host), and invisible until Start().
        auto container = compositor.CreateContainerVisual();
        container.Size({ _width, kAgentSweepBarHeight });
        container.Clip(compositor.CreateInsetClip());
        container.IsVisible(false);
        container.Children().InsertAtTop(light);

        // The travel: "Progress" runs 0 -> 1 linearly and starts over at once (the light re-enters from the left as soon as it
        // has left on the right), "Width" is the host's width. Offset.X = Width * (Progress * (1 + share) - share): at 0 the
        // light lies just beyond the left end (-share x Width), at 1 just beyond the right end (Width).
        auto travel = compositor.CreatePropertySet();
        travel.InsertScalar(L"Width", _width);
        travel.InsertScalar(L"Progress", 0.0f);
        auto progress = AgentMakeScalarLoop(compositor, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, kAgentSweepBarCycle, std::chrono::milliseconds{ 0 }, nullptr);
        auto offset = compositor.CreateExpressionAnimation(L"travel.Width * (travel.Progress * (1.0 + share) - share)");
        offset.SetReferenceParameter(L"travel", travel);
        offset.SetScalarParameter(L"share", kAgentSweepBarLightShare);

        // Attach last, and keep the pieces only once everything is built: a refusal part-way leaves this object unbuilt, so
        // the next Start() retries the whole build instead of using half of one.
        winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(_host, container);
        _container = std::move(container);
        _light = std::move(light);
        _stopLeft = std::move(stopLeft);
        _stopPeak = std::move(stopPeak);
        _stopRight = std::move(stopRight);
        _travel = std::move(travel);
        _progress = std::move(progress);
        _offset = std::move(offset);
    }

    void AgentSweepBar::Start()
    {
        if (!_host)
        {
            return; // inert
        }
        if (!_container)
        {
            _Build(); // the first request this strip shows: build its light now, never before
        }
        _container.IsVisible(true);
        // Visual and property-set animations on objects XAML does not know about: no UI-thread work per frame. The loop
        // first, so the expression's first frame already reads a running "Progress".
        _travel.StartAnimation(L"Progress", _progress);
        _light.StartAnimation(L"Offset.X", _offset);
    }

    void AgentSweepBar::Stop()
    {
        if (!_container)
        {
            return; // never built: nothing runs
        }
        _light.StopAnimation(L"Offset.X");
        _travel.StopAnimation(L"Progress");
        // Our own visuals, so the resting state is set outright: hidden, the light back at the left end (a direct set also
        // detaches anything still bound), "Progress" at its start — the next Start() begins a clean sweep.
        _container.IsVisible(false);
        _light.Offset({ 0.0f, 0.0f, 0.0f });
        _travel.InsertScalar(L"Progress", 0.0f);
    }

    AgentWorkingIndicator::AgentWorkingIndicator(winrt::Windows::UI::Xaml::UIElement dot, winrt::Windows::UI::Xaml::UIElement sweepHost, const winrt::Windows::UI::Color& color) :
        _dot{ dot },
        // 1.0 -> low -> 1.0: begun and ended on the dot's still 1.0 (see kAgentWorkingBreathLow). The sweep host is the anchor:
        // it is not the dot, and it gets its own child visual anyway, so its asking for the compositor costs nothing more.
        _breath{ sweepHost, std::move(dot), { { 0.0f, 1.0f }, { 0.5f, kAgentWorkingBreathLow }, { 1.0f, 1.0f } }, kAgentWorkingBreathCycle, std::chrono::milliseconds{ 0 } },
        _sweep{ std::move(sweepHost) }
    {
        _sweep.SetColor(color); // kept until the light is built (never throws)
    }

    void AgentWorkingIndicator::SetWidth(float width) noexcept
    {
        _sweep.SetWidth(width);
    }

    void AgentWorkingIndicator::SetRunning(bool running) noexcept
    {
        // THE SWEEP: on the edges of `running` only. The flag is taken FIRST, so a refused start is still answered by the
        // next "false" (Stop is safe on a bar that never started) and a refused stop is not retried on every repaint.
        if (running != _running)
        {
            _running = running;
            try
            {
                if (running)
                {
                    _sweep.Start();
                }
                else
                {
                    _sweep.Stop();
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(running ? L"AgentWorkingIndicator: start the sweep" : L"AgentWorkingIndicator: stop the sweep");
            }
        }
        // THE BREATH: while running AND the dot shows, re-checked at every call (one Visibility read): a dot hidden by its
        // owner is not animated for nobody, and it starts breathing once it shows again while the agent still runs.
        try
        {
            const bool breathe = _running && _dot && _dot.Visibility() == winrt::Windows::UI::Xaml::Visibility::Visible;
            if (breathe != _breathing)
            {
                _breathing = breathe; // first, for the same reason as the sweep's flag (Stop is safe on a loop that never ran)
                if (breathe)
                {
                    _breath.Start();
                }
                else
                {
                    _breath.Stop();
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentWorkingIndicator: the dot's breath");
        }
    }

    // ===== The AI toggles' signals (SIDE_PANEL.md §2h "The AI toggle's signals"; the declarations explain the design) =========

    namespace
    {
        // The signals' colors — the AI strips' own, so a toggle and a strip say the same thing in the same color: the working
        // blue (the strip's busy dot and sweep), the answered green and the failed red (the strip dot's), each outcome with a
        // lighter ink for the 10 px letters (the darker stroke colors read as muddy on a glyph that small, on the box's fill).
        constexpr winrt::Windows::UI::Color kAiToggleWorking{ 0xFF, 0x4E, 0xA1, 0xFF };
        constexpr winrt::Windows::UI::Color kAiToggleAnswered{ 0xFF, 0x5C, 0xB8, 0x5C };
        constexpr winrt::Windows::UI::Color kAiToggleAnsweredInk{ 0xFF, 0x86, 0xDC, 0x86 };
        constexpr winrt::Windows::UI::Color kAiToggleFailed{ 0xFF, 0xE5, 0x53, 0x3D };
        constexpr winrt::Windows::UI::Color kAiToggleFailedInk{ 0xFF, 0xFF, 0x8F, 0x7D };

        // The tail's TrimOffset lead over the head's, modulo 1: the tail window [P + lag, P + lag + tail] wraps to
        // [P - (tail - head), P + head] — it ends exactly where the head ends, and reaches back behind it.
        constexpr float kOrbitTailLag = 1.0f - (kAgentOrbitLightTailShare - kAgentOrbitLightHeadShare);

        // The tail's stroke color: the head's at kAgentOrbitLightTailOpacity of its alpha (a sprite shape has no Opacity of
        // its own, so the dimming is in the brush).
        // Parameters: color - the head's color.
        // Returns: the same color with the scaled alpha (rounded). Never throws.
        winrt::Windows::UI::Color OrbitTailColor(const winrt::Windows::UI::Color& color) noexcept
        {
            return { static_cast<uint8_t>(static_cast<float>(color.A) * kAgentOrbitLightTailOpacity + 0.5f), color.R, color.G, color.B };
        }
    }

    AgentOrbitLight::AgentOrbitLight(winrt::Windows::UI::Xaml::UIElement host, float width, float height, float cornerRadius) :
        _host{ std::move(host) },
        _width{ width },
        _height{ height },
        _cornerRadius{ cornerRadius }
    {
    }

    void AgentOrbitLight::SetColor(const winrt::Windows::UI::Color& color) noexcept
    {
        try
        {
            _color = color;
            if (_headBrush)
            {
                // Both strokes follow: the tail is the head's color, dimmed.
                _headBrush.Color(color);
                _tailBrush.Color(OrbitTailColor(color));
            }
        }
        catch (...)
        {
            // The light keeps its previous color; the next SetColor retries (Rule #18: logged).
            ::Agentmaster::AgentLogCaughtException(L"AgentOrbitLight::SetColor");
        }
    }

    void AgentOrbitLight::_Build()
    {
        // The thread's cached compositor; the host is asked only by the thread's first animation.
        const auto compositor = AgentCompositorOf(_host);
        // `!(x > 0)` also catches NaN, which a comparison with 0 alone would hand to Composition.
        const float width = !(_width > 0.0f) ? 0.0f : _width;
        const float height = !(_height > 0.0f) ? 0.0f : _height;
        const float cornerRadius = !(_cornerRadius > 0.0f) ? 0.0f : _cornerRadius;
        // The path runs along the MIDDLE of the stroke, half a stroke inside the outline, so the whole stroke lies inside the
        // toggle and its outer edge follows the toggle's own corner radius (the path's radius is that much smaller).
        const float inset = kAgentOrbitLightStroke / 2.0f;
        const float pathWidth = width > kAgentOrbitLightStroke ? width - kAgentOrbitLightStroke : 0.0f;
        const float pathHeight = height > kAgentOrbitLightStroke ? height - kAgentOrbitLightStroke : 0.0f;
        const float pathRadius = cornerRadius > inset ? cornerRadius - inset : 0.0f;
        const auto makePath = [&](float share) {
            auto path = compositor.CreateRoundedRectangleGeometry();
            path.Offset({ inset, inset });
            path.Size({ pathWidth, pathHeight });
            path.CornerRadius({ pathRadius, pathRadius });
            // Both ends STATED: WinUI reads an untouched TrimEnd as 1 (the whole path), and the window must be exactly
            // [0, share] for the offsets to place it.
            path.TrimStart(0.0f);
            path.TrimEnd(share);
            return path;
        };
        const auto makeStroke = [&](const WUC::CompositionGeometry& path, const WUC::CompositionColorBrush& brush) {
            auto shape = compositor.CreateSpriteShape(path);
            shape.StrokeBrush(brush);
            shape.StrokeThickness(kAgentOrbitLightStroke);
            // Round ends: the mock-up's light, a soft head instead of a cut-off bar.
            shape.StrokeStartCap(WUC::CompositionStrokeCap::Round);
            shape.StrokeEndCap(WUC::CompositionStrokeCap::Round);
            return shape;
        };
        WUC::CompositionGeometry headPath = makePath(kAgentOrbitLightHeadShare);
        WUC::CompositionGeometry tailPath = makePath(kAgentOrbitLightTailShare);
        auto headBrush = compositor.CreateColorBrush(_color);
        auto tailBrush = compositor.CreateColorBrush(OrbitTailColor(_color));

        auto visual = compositor.CreateShapeVisual();
        visual.Size({ width, height });
        visual.Shapes().Append(makeStroke(tailPath, tailBrush)); // the tail first: the head draws over its front part
        visual.Shapes().Append(makeStroke(headPath, headBrush));
        visual.IsVisible(false); // shown by Start()

        // The travel: "Progress" runs 0 -> 1 linearly and starts over at once — the window slides once around the path and,
        // taken modulo 1, lands exactly where it began, so the cycles join without a seam.
        auto travel = compositor.CreatePropertySet();
        travel.InsertScalar(L"Progress", 0.0f);
        auto progress = AgentMakeScalarLoop(compositor, { { 0.0f, 0.0f }, { 1.0f, 1.0f } }, kAgentOrbitLightCycle, std::chrono::milliseconds{ 0 }, nullptr);
        auto headOffset = compositor.CreateExpressionAnimation(L"travel.Progress");
        headOffset.SetReferenceParameter(L"travel", travel);
        auto tailOffset = compositor.CreateExpressionAnimation(L"travel.Progress + lag");
        tailOffset.SetReferenceParameter(L"travel", travel);
        tailOffset.SetScalarParameter(L"lag", kOrbitTailLag);
        // The stopped look the paths start in (Stop() puts them back here).
        headPath.TrimOffset(0.0f);
        tailPath.TrimOffset(kOrbitTailLag);

        // Attach last, and keep the pieces only once everything is built: a refusal part-way leaves this object unbuilt, so
        // the next Start() retries the whole build instead of using half of one.
        winrt::Windows::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(_host, visual);
        _visual = std::move(visual);
        _headBrush = std::move(headBrush);
        _tailBrush = std::move(tailBrush);
        _headPath = std::move(headPath);
        _tailPath = std::move(tailPath);
        _travel = std::move(travel);
        _progress = std::move(progress);
        _headOffset = std::move(headOffset);
        _tailOffset = std::move(tailOffset);
    }

    void AgentOrbitLight::Start()
    {
        if (!_host)
        {
            return; // inert
        }
        if (!_visual)
        {
            _Build(); // the first request this toggle signals: build its light now, never before
        }
        _visual.IsVisible(true);
        // Property-set and geometry animations on objects XAML does not know about: no UI-thread work per frame. The loop
        // first, so the expressions' first frame already reads a running "Progress".
        _travel.StartAnimation(L"Progress", _progress);
        _headPath.StartAnimation(L"TrimOffset", _headOffset);
        _tailPath.StartAnimation(L"TrimOffset", _tailOffset);
    }

    void AgentOrbitLight::Stop()
    {
        if (!_visual)
        {
            return; // never built: nothing runs
        }
        _headPath.StopAnimation(L"TrimOffset");
        _tailPath.StopAnimation(L"TrimOffset");
        _travel.StopAnimation(L"Progress");
        // Our own objects, so the resting state is set outright: hidden, both windows back at the path's start, "Progress" at
        // 0 — the next Start() begins a clean lap.
        _visual.IsVisible(false);
        _travel.InsertScalar(L"Progress", 0.0f);
        _headPath.TrimOffset(0.0f);
        _tailPath.TrimOffset(kOrbitTailLag);
    }

    AgentAiToggleOverlays AgentMakeAiToggleOverlays(double toggleWidth,
                                                    double toggleHeight,
                                                    const winrt::Windows::UI::Xaml::Thickness& toggleMargin,
                                                    winrt::Windows::UI::Xaml::HorizontalAlignment horizontal,
                                                    winrt::Windows::UI::Xaml::VerticalAlignment vertical)
    {
        using winrt::Windows::UI::Xaml::Controls::Border;
        AgentAiToggleOverlays overlays;

        // The orbit's host: the toggle's own box, so the light's path (AgentOrbitLight's width / height) IS the toggle's outline.
        Border host;
        host.Width(toggleWidth);
        host.Height(toggleHeight);
        host.Margin(toggleMargin);
        host.HorizontalAlignment(horizontal);
        host.VerticalAlignment(vertical);
        host.IsHitTestVisible(false);
        overlays.orbitHost = host;

        // The outline: grown on every side, and every side's margin shrunk by the same amount, which keeps its center on the
        // toggle's for every alignment — an aligned edge moves out by `grow` (Right: the right margin), a centered axis grows
        // equally at both ends, and the margin on an unaligned side only widens the slot it is placed in.
        const double grow = kAgentAiToggleOutlineGrow;
        winrt::Windows::UI::Xaml::Thickness margin = toggleMargin;
        margin.Left -= grow;
        margin.Right -= grow;
        margin.Top -= grow;
        margin.Bottom -= grow;
        Border outline;
        outline.Width(toggleWidth + 2.0 * grow);
        outline.Height(toggleHeight + 2.0 * grow);
        outline.Margin(margin);
        outline.HorizontalAlignment(horizontal);
        outline.VerticalAlignment(vertical);
        outline.BorderThickness(winrt::Windows::UI::Xaml::ThicknessHelper::FromUniformLength(kAgentAiToggleOutlineThickness));
        outline.CornerRadius(winrt::Windows::UI::Xaml::CornerRadiusHelper::FromUniformRadius(kAgentAiToggleOutlineRadius));
        outline.IsHitTestVisible(false);
        outline.Visibility(winrt::Windows::UI::Xaml::Visibility::Collapsed); // shown only while an answer waits (Show)
        overlays.outline = outline;
        return overlays;
    }

    AgentAiToggleSignal::AgentAiToggleSignal(winrt::Windows::UI::Xaml::Controls::Control toggle,
                                             winrt::Windows::UI::Xaml::UIElement orbitHost,
                                             winrt::Windows::UI::Xaml::Controls::Border outline,
                                             float width,
                                             float height,
                                             float cornerRadius) :
        _toggle{ std::move(toggle) },
        _outline{ outline },
        _orbit{ orbitHost, width, height, cornerRadius },
        // The blink's anchor is the orbit host: an element of the same thread that is NOT the outline (AgentCompositorOf),
        // held weakly by the blink.
        _blink{ orbitHost, std::move(outline) }
    {
        _orbit.SetColor(kAiToggleWorking); // kept until the light is built (never throws)
    }

    void AgentAiToggleSignal::Show(::Agentmaster::AiToggleSignal look) noexcept
    {
        using ::Agentmaster::AiToggleSignal;
        using winrt::Windows::UI::Xaml::Visibility;
        if (!_toggle || look == _shown)
        {
            return; // inert, or nothing changed: a repaint per agent event costs this compare
        }
        // Recorded FIRST: a part that is refused below is retried at the next change, never on every repaint.
        _shown = look;
        const bool orbit = look == AiToggleSignal::Running;
        const bool outcome = look == AiToggleSignal::Answered || look == AiToggleSignal::Failed;

        // THE ORBIT — on the edges of Running only (a restart would jump the light back to the path's start). The flag is
        // taken first, so a refused start is answered by the next change's Stop (safe on a light that never ran).
        if (orbit != _orbiting)
        {
            _orbiting = orbit;
            try
            {
                if (orbit)
                {
                    _orbit.Start();
                }
                else
                {
                    _orbit.Stop();
                }
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(orbit ? L"AgentAiToggleSignal: start the orbit" : L"AgentAiToggleSignal: stop the orbit");
            }
        }

        // THE OUTLINE — an outcome colors it, shows it and makes it follow the unread rings' clock (the blink joins whatever
        // phase the rings are in: lockstep); every other signal stops the blink BEFORE collapsing it, so the outline is never
        // left following a clock while hidden (a held clock keeps the compositor animating for nobody). Answered -> Failed
        // without a rest only recolors it: the blink goes on.
        try
        {
            if (outcome)
            {
                _outline.BorderBrush(winrt::Windows::UI::Xaml::Media::SolidColorBrush{ look == AiToggleSignal::Failed ? kAiToggleFailed : kAiToggleAnswered });
                if (_outline.Visibility() != Visibility::Visible)
                {
                    _outline.Visibility(Visibility::Visible);
                }
                if (!_blinking)
                {
                    _blinking = true; // first, like the orbit's flag: Stop() is safe on a blink whose Start() was refused
                    _blink.Start();
                }
            }
            else
            {
                if (_blinking)
                {
                    _blinking = false;
                    _blink.Stop(); // a static Opacity 1.0 ends the follow (AgentLockstepBlink) and releases the clock
                }
                if (_outline.Visibility() != Visibility::Collapsed)
                {
                    _outline.Visibility(Visibility::Collapsed);
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentAiToggleSignal: the outline");
        }

        // THE LETTERS — a LOCAL Foreground, which only the toggle's rest state shows (its template's hover, pressed and checked
        // states paint the content with their own brushes), cleared at rest so the toggle reads exactly as it did before.
        try
        {
            switch (look)
            {
            case AiToggleSignal::Running:
                _toggle.Foreground(winrt::Windows::UI::Xaml::Media::SolidColorBrush{ kAiToggleWorking });
                break;
            case AiToggleSignal::Answered:
                _toggle.Foreground(winrt::Windows::UI::Xaml::Media::SolidColorBrush{ kAiToggleAnsweredInk });
                break;
            case AiToggleSignal::Failed:
                _toggle.Foreground(winrt::Windows::UI::Xaml::Media::SolidColorBrush{ kAiToggleFailedInk });
                break;
            case AiToggleSignal::Rest:
            default:
                _toggle.ClearValue(winrt::Windows::UI::Xaml::Controls::Control::ForegroundProperty());
                break;
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"AgentAiToggleSignal: the letters");
        }
    }
}
