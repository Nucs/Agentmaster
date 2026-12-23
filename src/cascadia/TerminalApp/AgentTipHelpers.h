// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the ONE hover-tooltip recipe for islands-hosted UI, shared by the Manager
// content (AgentManagerContent), the full-window Sessions page, the per-tab overlay, and the
// tab-strip (thin TU-local wrappers, SessSetTip/etc., delegate here — the AgentStatusColors.h
// convergence pattern). ToolTipService's auto-dismiss bookkeeping is unreliable under XAML
// Islands (it keys on window-level pointer state the island input path doesn't deliver): a
// tip opened on hover routinely OUTLIVES the pointer leaving the element — and a boxed-string
// tip can't even be closed programmatically (GetToolTip returns the string, not a ToolTip).
//
// ⚠ ARCHITECTURE — ONE SHARED TIP PER UI THREAD, ZERO leak-prone state per element.
// The previous revision of this helper allocated, PER CALL: a ToolTip control (+ boxed string)
// + FOUR capturing event delegates + a shared_ptr'd DispatcherTimer holder, and registered the
// ToolTip with ToolTipService AT BUILD TIME (SetToolTip). Under XAML Islands the framework-side
// bookkeeping that SetToolTip creates is never torn down (the same broken half of ToolTipService
// this helper exists to work around), so every tipped element was PEGGED — and the Manager
// surfaces RECREATE their tipped elements on every registry-notify rebuild (~100 tips/refresh,
// two windows). Measured in production 2026-07-06: ~7.5 MILLION live tip clusters ≈ 68 GB of
// committed heap after 36 h (heap census: the two AgentSetTip handler-delegate vtables + the
// make_shared control block at ~1:1:1, plus ~1.5 billion Windows.UI.Xaml object refs), which
// exhausted system commit; XAML's composition pipeline took fatal allocation failures and
// latched dead — a window that pumps messages but never repaints ("frozen but not hung").
//
// The recipe now inverts the ownership. Cost PER ELEMENT is only:
//   - two custom attached DependencyProperties (tip text + optional open delay) — plain sparse
//     property-store values that die with the element; NO service, NO registration;
//   - three CAPTURE-LESS pointer handlers (Entered/Moved/Exited) that route to the shared host.
// Everything stateful lives in ONE per-UI-thread host (heap-allocated + deliberately leaked —
// no XAML refs in a destructing thread_local): one ToolTip control, one one-shot open timer,
// one 1 s watchdog (armed only while a tip is open), a weak ref to the armed element, and a
// STRONG ref to the open owner (held only while its tip is open, so close can ALWAYS detach).
// The framework's ToolTipService is touched ONLY for the duration of a real, user-driven
// hover-open (SetToolTip(owner, tip) right before IsOpen(true); SetToolTip(owner, nullptr) on
// close), so its per-registration bookkeeping is bounded by actual hovers — not rebuild churn.
//
// Behavior preserved from the old recipe:
//  - OPEN FAST: ~1/3 of the system tooltip hover time (SPI_GETMOUSEHOVERTIME, default 400 ms
//    ⇒ ~133 ms), per-call overridable (the dense Triage-Board cards hold back 4 s, the side
//    panel's two drag separators 7 s — a tip that opens while the user aims at a thin bar to drag
//    it gets in the way of the drag).
//  - Open only after the pointer comes to REST: while the tip is still waiting to open, a move
//    RE-ARMS the one-shot; once OPEN, moves are ignored (the flicker fix — opening a popup fires
//    a synthetic PointerMoved that would otherwise close+reopen it forever).
//  - CLICK-THROUGH: the tip is IsHitTestVisible(false), so it never eats the click it pops
//    up under.
//  - Always DARK (the tip renders in the popup root and does not inherit the host's forced
//    dark theme).
//  - Never crash over a tip: opening is gated on the owner still being loaded, wrapped in a
//    try/catch (an owner-less ToolTip open is a stowed 0xC000027B fail-fast in
//    Windows.UI.Xaml.dll), and a watchdog closes a tip whose owner was rebuilt away under a
//    parked pointer (the per-element Unloaded hook this replaces).
//
// WinRT XAML types, so this lives in TerminalApp, NOT the plain-C++ AgentMaster/ engine
// directory. Include from .cpp TUs only (relies on the pch projections, like the rest of
// TerminalApp).

#pragma once

#include <chrono> // the fast-open timer interval
#include <optional> // the optional per-call open-delay override

// The pch pulls the Xaml SUB-namespaces (Controls/Input/Media/…) but not these two, which the
// attached-property registration needs: the base namespace header defines PropertyMetadata's
// constructor + DependencyProperty's statics, Interop defines TypeName/xaml_typename.
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Interop.h>
#include <winrt/Windows.UI.Xaml.Automation.h> // AutomationProperties — the tip text becomes the element's help text (SyncHelpTextFromTip)

#include "AgentCatchLog.h" // AgentLogCaughtException — full-detail swallowed-exception forensics (type/hr/msg + throw stacks)

namespace winrt::TerminalApp::implementation
{
    namespace agent_tip_details
    {
        // The two attached properties carrying the per-element tip state. Registered ONCE per
        // process (thread-safe function-local static); the (FrameworkElement, "Agentmaster*")
        // names cannot collide with anything the framework registers. Plain property-store
        // values: setting them creates NO framework-side registration and they are released
        // with the element.
        inline winrt::Windows::UI::Xaml::DependencyProperty TipTextProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterTipText",
                winrt::xaml_typename<winrt::hstring>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(winrt::hstring{}) });
            return prop;
        }

        inline winrt::Windows::UI::Xaml::DependencyProperty TipDelayMsProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterTipDelayMs",
                winrt::xaml_typename<int32_t>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(static_cast<int32_t>(0)) });
            return prop;
        }

        // Optional per-element tooltip PLACEMENT (Agentmaster): an int PlacementMode value, or -1 (the
        // default) meaning "leave the ToolTip's own default placement (unset)". Opt-in via
        // AgentSetTipPlacement. Used by the summary panel's thin (6px) resize grips (Top) so the tip is
        // offset OFF the bar instead of popping right over it — the near-pointer tip landed on the grip
        // and, dragging it downward, sat in the drag path and blocked the grab. Plain property-store
        // value; dies with the element (same zero-registration contract as TipDelayMs — never touch
        // ToolTipService at build).
        inline winrt::Windows::UI::Xaml::DependencyProperty TipPlacementProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterTipPlacement",
                winrt::xaml_typename<int32_t>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(static_cast<int32_t>(-1)) });
            return prop;
        }

        // Optional per-element tooltip TITLE (Agentmaster, LocalTooltip): a heading shown above the tip
        // text when the tip renders in a designated-area LocalTooltip panel (AgentLocalTooltip.h). The
        // panel usually DERIVES a title from the element itself (its Header / string Content); this is
        // the explicit override for elements with none (or a wrong one). The floating tip ignores it.
        // Plain property-store value; dies with the element (the TipDelayMs contract).
        inline winrt::Windows::UI::Xaml::DependencyProperty TipTitleProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterTipTitle",
                winrt::xaml_typename<winrt::hstring>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(winrt::hstring{}) });
            return prop;
        }

        // Agentmaster (accessibility, E2E_TESTING.md §6.3): boxed true once AgentSetTip has written the element's
        // AutomationProperties.HelpText from its tip text — the marker that lets a later AgentSetTip keep that help
        // text in step with the tip (a card re-tipped on every rebuild, a chip whose tip follows its state) while a
        // HelpText the element's BUILDER set itself is never overwritten. Plain property-store value; dies with the
        // element (the TipDelayMs contract).
        inline winrt::Windows::UI::Xaml::DependencyProperty TipOwnsHelpTextProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterTipOwnsHelpText",
                winrt::xaml_typename<bool>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(false) });
            return prop;
        }

        // Agentmaster (accessibility, E2E_TESTING.md §6.3): make the tip text the element's UI Automation HELP TEXT —
        // what a screen reader reads after the name ("Settings, button, Model and launch options, …") and what the e2e
        // suite reads to tell controls apart. Written when the element has no HelpText yet (then marked as ours) and
        // kept in step while it is ours; a HelpText its builder set is left alone. HelpText never changes the NAME, so
        // no lookup by name (a toggle's LOCAL, a placeholder) moves. Change-gated: an equal text is not written again.
        //   el  - the tipped element.
        //   tip - its new tip text (non-empty: AgentSetTip returns before this for an empty one).
        // Throws what a DependencyProperty read/write on a live UI-thread element throws (AgentSetTip's own contract).
        inline void SyncHelpTextFromTip(const winrt::Windows::UI::Xaml::UIElement& el, const winrt::hstring& tip)
        {
            using winrt::Windows::UI::Xaml::Automation::AutomationProperties;
            const bool ours = winrt::unbox_value_or<bool>(el.ReadLocalValue(TipOwnsHelpTextProperty()), false);
            if (!ours)
            {
                if (el.ReadLocalValue(AutomationProperties::HelpTextProperty()) != winrt::Windows::UI::Xaml::DependencyProperty::UnsetValue())
                {
                    return; // the builder gave it a help text of its own: never overwrite it
                }
                el.SetValue(TipOwnsHelpTextProperty(), winrt::box_value(true));
            }
            if (AutomationProperties::GetHelpText(el) != tip)
            {
                AutomationProperties::SetHelpText(el, tip);
            }
        }

        // LocalTooltip SCOPE marker (Agentmaster, AgentLocalTooltip.h): boxed true on a scope ROOT whose
        // descendants' AgentSetTip texts render in a designated-area panel instead of the floating tip —
        // the open tick suppresses the shared ToolTip for any element under a marked ancestor. The value
        // is a live SWITCH, not a one-shot: the LocalTooltip's anchor logic flips it false while the
        // window is too narrow to host the panel (no room left of the anchor), restoring the classic
        // floating tips, and back true when room returns. Plain property-store value on the scope root.
        inline winrt::Windows::UI::Xaml::DependencyProperty LocalTipScopeProperty()
        {
            static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
                L"AgentmasterLocalTipScope",
                winrt::xaml_typename<bool>(),
                winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
                winrt::Windows::UI::Xaml::PropertyMetadata{ winrt::box_value(false) });
            return prop;
        }

        // The open delay DEFAULTS to 1/3 of the system tooltip hover time (process-global; read
        // once); a caller may OVERRIDE it per element via the delay attached property.
        inline std::chrono::milliseconds DefaultOpenDelay()
        {
            static const auto delay = []() {
                unsigned int hoverMs{ 400 };
                if (!::SystemParametersInfoW(SPI_GETMOUSEHOVERTIME, 0, &hoverMs, 0) || hoverMs == 0)
                {
                    hoverMs = 400;
                }
                return std::chrono::milliseconds{ hoverMs / 3 };
            }();
            return delay;
        }

        // The per-UI-thread shared tip host — the ONLY stateful part of the recipe. thread_local
        // (not process-global): every window's XAML tree lives on a UI thread, and pointer events,
        // DispatcherTimers, and the ToolTip itself are all thread-affine.
        //
        // (A raw DispatcherTimer pair rather than the codebase's ThrottledFunc: ThrottledFunc bakes
        // its delay in at construction, which can't serve the per-element delay override — the
        // board cards' 4 s hold-back vs the ~133 ms default — without one instance per delay.)
        struct TipHost
        {
            winrt::Windows::UI::Xaml::Controls::ToolTip tip{ nullptr }; // created lazily, reused forever
            winrt::Windows::UI::Xaml::DispatcherTimer openTimer{ nullptr }; // one-shot hover-rest timer
            winrt::Windows::UI::Xaml::DispatcherTimer watchdog{ nullptr }; // runs ONLY while a tip is open
            winrt::weak_ref<winrt::Windows::UI::Xaml::UIElement> armed{ nullptr }; // element awaiting open
            // The element whose tip is OPEN — a STRONG ref ON PURPOSE, held only for the open
            // duration (a real hover): it guarantees CloseOpenTip can ALWAYS detach the shared tip
            // from its owner (SetToolTip(owner, nullptr)). With a weak ref, an owner rebuilt away
            // and fully released while its tip was open would resolve null at close, and that
            // hover's ToolTipService registration — the very thing the islands leak class never
            // tears down — would be left attached forever.
            winrt::Windows::UI::Xaml::UIElement openOwner{ nullptr };
            // LocalTooltip (Agentmaster): how many local-tip SCOPES ever attached on this UI thread
            // (AgentLocalTooltip::AttachScope) — the fast-path gate that keeps the open tick's
            // suppression walk-up (InsideLocalTipScope) at literally zero cost for a window that
            // never created one. Never decremented: a scope root lives for its content's lifetime,
            // and a stale positive count only costs the µs ancestor walk, never a wrong answer.
            int localTipScopes{ 0 };
        };

        inline TipHost& Host()
        {
            // Heap-allocated and DELIBERATELY LEAKED (one small struct per UI thread, alive for the
            // process): a plain `thread_local TipHost` would run its destructor at CRT thread/process
            // teardown and Release XAML objects (the ToolTip + timers) potentially AFTER the XAML
            // runtime / COM apartment for the thread is gone — a shutdown-crash class. The codebase
            // keeps no winrt refs in thread_local statics anywhere else; this is why.
            static thread_local TipHost* host = new TipHost();
            return *host;
        }

        // True while el is still in the live tree — the authoritative "safe to open / keep a tip
        // on it" test (an owner-less ToolTip open is a stowed 0xC000027B fail-fast in
        // Windows.UI.Xaml.dll; the open-tick and the watchdog MUST apply the identical rule).
        inline bool StillLoaded(const winrt::Windows::UI::Xaml::UIElement& el)
        {
            if (const auto fe = el.try_as<winrt::Windows::UI::Xaml::FrameworkElement>())
            {
                return fe.IsLoaded();
            }
            return true; // not a FrameworkElement (no IsLoaded) — assume live
        }

        // The one per-element tip-text read (the boxing contract in one place).
        inline winrt::hstring TipTextOf(const winrt::Windows::UI::Xaml::UIElement& el)
        {
            return winrt::unbox_value_or<winrt::hstring>(el.GetValue(TipTextProperty()), winrt::hstring{});
        }

        // LocalTooltip (Agentmaster): true when `el` sits under an ACTIVE local-tip scope root
        // (LocalTipScopeProperty boxed true on an ancestor, incl. el itself) — the floating tip
        // yields there; the scope's designated-area panel renders the text instead
        // (AgentLocalTooltip.h). A bounded parent walk of plain property reads (µs), and the open
        // tick only pays it at all once a scope EXISTS on the thread (TipHost::localTipScopes).
        inline bool InsideLocalTipScope(const winrt::Windows::UI::Xaml::UIElement& el)
        {
            winrt::Windows::UI::Xaml::DependencyObject node = el;
            for (int i = 0; i < 32 && node; ++i)
            {
                if (winrt::unbox_value_or<bool>(node.GetValue(LocalTipScopeProperty()), false))
                {
                    return true;
                }
                node = winrt::Windows::UI::Xaml::Media::VisualTreeHelper::GetParent(node);
            }
            return false;
        }

        // Close the currently-open shared tip (if any) and detach it from its owner. The service
        // attachment is removed as soon as the hover ends, so ToolTipService's islands-broken
        // per-registration bookkeeping never accumulates beyond the one live hover. The strong
        // openOwner ref guarantees the detach always runs (see TipHost).
        inline void CloseOpenTip()
        {
            auto& h = Host();
            if (h.watchdog)
            {
                h.watchdog.Stop();
            }
            if (h.tip)
            {
                try
                {
                    h.tip.IsOpen(false);
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"tip host close");
                }
            }
            if (h.openOwner)
            {
                winrt::Windows::UI::Xaml::Controls::ToolTipService::SetToolTip(h.openOwner, nullptr);
            }
            h.openOwner = nullptr;
        }

        // The one-shot open-timer tick: open the shared tip on the armed element, if it is still
        // alive, still in the tree, and still carries a tip text.
        inline void OnOpenTimerTick()
        {
            auto& h = Host();
            h.openTimer.Stop(); // one-shot (the tick can only come FROM openTimer): open once, then idle until the next hover
            const auto el = h.armed.get();
            if (!el)
            {
                return;
            }
            // An element detached by a board / table rebuild while the one-shot was pending must
            // NOT be opened on (the 0xC000027B owner-less-open fail-fast — see StillLoaded).
            if (!StillLoaded(el))
            {
                return;
            }
            const auto text = TipTextOf(el);
            if (text.empty())
            {
                return;
            }
            // LocalTooltip (Agentmaster): inside an ACTIVE local-tip scope the floating tip never
            // opens — the scope's designated-area panel (AgentLocalTooltip.h) is already rendering
            // this element's text from its own scope-level PointerMoved (immediately, no rest
            // delay). Gated on the thread ever having a scope so every other surface's open pays
            // nothing. Suppress-only: the arm/re-arm plumbing above is untouched, so a scope that
            // deactivates (the cramped-window fallback flips the marker false) serves floating
            // tips again with zero re-wiring.
            if (h.localTipScopes > 0 && InsideLocalTipScope(el))
            {
                return;
            }
            CloseOpenTip(); // a tip open on another element (rebuilt-away owner, fast hover shift) yields first
            if (!h.tip)
            {
                winrt::Windows::UI::Xaml::Controls::ToolTip t;
                // CLICK-THROUGH: a ToolTip renders in a Popup whose content is hit-testable by
                // default, and we open FAST — so the tip routinely pops up right under where the
                // user is about to click and would EAT the click. A tooltip is purely informational
                // and never needs pointer input: hit-test-invisible makes the whole popup
                // transparent to input, and the click falls THROUGH to the element below.
                t.IsHitTestVisible(false);
                // Every surface that uses AgentSetTip is forced dark, but a ToolTip renders in the
                // popup ROOT — it does NOT inherit the host's RequestedTheme, and ToolTipService
                // theme propagation is unreliable under XAML Islands. Pin it Dark directly.
                t.RequestedTheme(winrt::Windows::UI::Xaml::ElementTheme::Dark);
                h.tip = t;
            }
            h.tip.Content(winrt::box_value(text));
            // Per-element PLACEMENT (Agentmaster): most tips keep the framework default (unset); an element
            // may OPT IN (AgentSetTipPlacement) to an explicit placement — the summary panel's resize grips
            // pin Top so the tip is offset ABOVE the thin bar instead of popping over it and blocking the
            // drag. Applied on EVERY open (before IsOpen so the first layout is placed): the ToolTip is
            // shared + reused, so a grip's Top must be CLEARED for the next element — and cleared by
            // ClearValue (restore the UNSET default), NOT by setting a value, so a non-opt-in tip behaves
            // byte-identically to before this change (whatever the framework's untouched default placement is).
            {
                const auto placeVal = winrt::unbox_value_or<int32_t>(el.GetValue(TipPlacementProperty()), -1);
                if (placeVal >= 0)
                {
                    h.tip.Placement(static_cast<winrt::Windows::UI::Xaml::Controls::Primitives::PlacementMode>(placeVal));
                }
                else
                {
                    h.tip.ClearValue(winrt::Windows::UI::Xaml::Controls::ToolTip::PlacementProperty());
                }
            }
            // Attach to the owner ONLY for the duration of the open — SetToolTip is what gives the
            // tip its placement (relative to the owner; the shipping MinMaxCloseControl pattern:
            // no PlacementTarget, so the tip holds no reference back to the element).
            winrt::Windows::UI::Xaml::Controls::ToolTipService::SetToolTip(el, h.tip);
            try
            {
                h.tip.IsOpen(true);
            }
            catch (...)
            {
                // A tooltip that can't open is moot — never crash over a tip. Detach again so the
                // failed open leaves no service registration behind.
                ::Agentmaster::AgentLogCaughtException(L"tip host open");
                winrt::Windows::UI::Xaml::Controls::ToolTipService::SetToolTip(el, nullptr);
                return;
            }
            h.openOwner = el;
            // Watchdog: an element REBUILT AWAY under a parked pointer never fires PointerExited,
            // and this recipe deliberately hooks no per-element Unloaded — so a 1 s liveness check
            // (running ONLY while a tip is open) closes the tip once its owner leaves the tree.
            if (!h.watchdog)
            {
                winrt::Windows::UI::Xaml::DispatcherTimer wd;
                wd.Interval(std::chrono::milliseconds{ 1000 });
                wd.Tick([](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                    const auto& owner = Host().openOwner;
                    if (!owner || !StillLoaded(owner))
                    {
                        CloseOpenTip();
                    }
                });
                h.watchdog = wd;
            }
            h.watchdog.Start();
        }

        // Arm (or re-arm) the one-shot open timer for `el`, using its per-element delay override
        // when set (the board cards' 4 s hold-back) else the fast process default.
        inline void ArmOpenTimer(const winrt::Windows::UI::Xaml::UIElement& el)
        {
            auto& h = Host();
            h.armed = el;
            if (!h.openTimer)
            {
                winrt::Windows::UI::Xaml::DispatcherTimer dt;
                dt.Tick([](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::Foundation::IInspectable&) {
                    OnOpenTimerTick();
                });
                h.openTimer = dt;
            }
            const auto overrideMs = winrt::unbox_value_or<int32_t>(el.GetValue(TipDelayMsProperty()), 0);
            const auto delay = overrideMs > 0 ? std::chrono::milliseconds{ overrideMs } : DefaultOpenDelay();
            h.openTimer.Stop();
            h.openTimer.Interval(delay);
            h.openTimer.Start();
        }

        // The three capture-less per-element handlers. They allocate nothing beyond the delegate
        // wrapper itself and hold no state — all routing resolves through the thread-local host.
        inline void OnTipPointerEntered(const winrt::Windows::Foundation::IInspectable& sender)
        {
            const auto el = sender.try_as<winrt::Windows::UI::Xaml::UIElement>();
            if (!el)
            {
                return;
            }
            if (TipTextOf(el).empty())
            {
                return;
            }
            ArmOpenTimer(el);
        }

        // Open the tip only after the pointer comes to REST — without flickering once it is up.
        // While the tip is still WAITING to open, a move means "not at rest yet", so RE-ARM the
        // one-shot. Once the tip is OPEN, do NOTHING on move: opening a mouse-relative popup fires
        // a SYNTHETIC PointerMoved (the input system re-hit-tests when the popup appears), and a
        // close-on-move here would re-arm → reopen → another synthetic move → a self-sustaining
        // flicker that runs even with the mouse perfectly still. Clicks already fall through the
        // open tip via IsHitTestVisible(false), so a lingering tip never swallows a click.
        inline void OnTipPointerMoved(const winrt::Windows::Foundation::IInspectable& sender)
        {
            auto& h = Host();
            if (h.tip && h.tip.IsOpen())
            {
                return;
            }
            const auto el = sender.try_as<winrt::Windows::UI::Xaml::UIElement>();
            if (!el)
            {
                return;
            }
            if (h.armed.get() == el)
            {
                ArmOpenTimer(el); // restart: the rest-detection re-arm
                return;
            }
            // NESTED tips (a tipped row containing tipped glyphs): exiting the inner element
            // cleared the arm, but the pointer never left the OUTER one — so its Entered will not
            // fire again. PointerMoved bubbles, so the outer element sees moves while the pointer
            // is inside it: re-arm it here when nothing is armed. While the INNER element is armed
            // the outer's bubbled moves land in the branch above (armed != el) and change nothing —
            // the innermost tip always wins.
            if (!h.armed.get() && !TipTextOf(el).empty())
            {
                ArmOpenTimer(el);
            }
        }

        inline void OnTipPointerExited(const winrt::Windows::Foundation::IInspectable& sender)
        {
            auto& h = Host();
            const auto el = sender.try_as<winrt::Windows::UI::Xaml::UIElement>();
            if (!el)
            {
                return;
            }
            if (h.armed.get() == el)
            {
                if (h.openTimer)
                {
                    h.openTimer.Stop();
                }
                h.armed = nullptr;
            }
            if (h.openOwner == el)
            {
                CloseOpenTip();
            }
        }
    }

    // Force-close el's tooltip — i.e. the shared host tip, when el is its current owner (the ONLY
    // explicit ToolTip that can exist on these surfaces in the host model). No-op otherwise.
    inline void AgentCloseTipOn(const winrt::Windows::UI::Xaml::UIElement& el)
    {
        auto& h = agent_tip_details::Host();
        if (h.openOwner == el)
        {
            agent_tip_details::CloseOpenTip();
        }
    }

    // Attach a hover tooltip to `el`: record the text (+ optional open-delay override) on the
    // element and wire it to the shared per-thread tip host. Re-calling on the same element just
    // UPDATES the recorded text/delay (no second handler set — the host reads the properties
    // fresh at open time, so the newest text always shows). No-op on an empty tip.
    // Agentmaster (accessibility, E2E_TESTING.md §6.3, 2026-10-23): the text also becomes the element's UI Automation
    // HELP TEXT (SyncHelpTextFromTip — unless its builder set one), so a screen reader and the e2e suite read what the
    // tooltip says without hovering. The NAME is untouched: a nameless glyph button is named explicitly at its build
    // site (AgentAutomation.h's NAMES rule), never from here.
    //   el                — the element to tip.
    //   tip               — the text; empty = no-op.
    //   openDelayOverride — this element's open delay (else ~1/3 of the system hover time).
    //   throws — whatever a property write on a live UI-thread element throws (callers run contained paths).
    inline void AgentSetTip(const winrt::Windows::UI::Xaml::UIElement& el,
                            const winrt::hstring& tip,
                            std::optional<std::chrono::milliseconds> openDelayOverride = std::nullopt)
    {
        namespace atd = agent_tip_details;
        if (tip.empty())
        {
            return;
        }
        // "Already wired" == the text property has a local value from a prior call. The three
        // pointer handlers are hooked exactly once per element, on the first call.
        const bool alreadyWired =
            el.ReadLocalValue(atd::TipTextProperty()) != winrt::Windows::UI::Xaml::DependencyProperty::UnsetValue();
        el.SetValue(atd::TipTextProperty(), winrt::box_value(tip));
        atd::SyncHelpTextFromTip(el, tip);
        if (openDelayOverride)
        {
            el.SetValue(atd::TipDelayMsProperty(), winrt::box_value(static_cast<int32_t>(openDelayOverride->count())));
        }
        if (alreadyWired)
        {
            // If THIS element's tip is showing right now, reflect the new text immediately (the
            // old recipe's live-update behavior — e.g. the Sessions "✕ filter" chip re-tipped on
            // every render while hovered); otherwise the host reads the DP fresh at open time.
            auto& h = atd::Host();
            if (h.tip && h.openOwner == el)
            {
                h.tip.Content(winrt::box_value(tip));
            }
            return;
        }
        el.PointerEntered([](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
            atd::OnTipPointerEntered(s);
        });
        el.PointerMoved([](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
            atd::OnTipPointerMoved(s);
        });
        el.PointerExited([](const winrt::Windows::Foundation::IInspectable& s, const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs&) {
            atd::OnTipPointerExited(s);
        });
    }

    // Silence `el`'s AgentSetTip tooltip WITHOUT unwiring it: the recorded text becomes EMPTY (every handler and
    // the open tick already treat an empty text as "no tip"), a pending open armed on `el` is cancelled, and an
    // open tip on `el` is closed. A later AgentSetTip(el, text) turns it back on WITHOUT a second handler set —
    // the empty string is still a LOCAL value, which is AgentSetTip's "already wired" test (ClearValue would
    // erase that marker, and the next AgentSetTip would wire the three handlers a second time).
    // Used by the side panel's cards when the summary area is hidden: a card then shows the RICH session tooltip
    // — a ToolTip attached to the card for its whole life (AgentSessionToolTipHost) — and this helper's shared
    // tip must stay off the card, because its open does ToolTipService::SetToolTip(card, sharedTip), REPLACING
    // the rich one, and its close does SetToolTip(card, nullptr), detaching it.
    // Also used by the side panel's two drag separators for the length of a drag (TerminalPage.AgentSidePanel.cpp):
    // the press calls this so a tip that is open closes and none can open mid-drag, and the drag's end gives the
    // text back with AgentSetTip. While a tip is open the host ignores moves and only a PointerExited closes it,
    // and a resize drag keeps the bar under the pointer, so an open tip could otherwise stay up during the drag.
    //   el — the element whose tip goes quiet; an element that was never tipped is left untouched (no wiring
    //        is created just to hold an empty text).
    //   throws — whatever a property write on a live UI-thread element throws (callers run contained paths).
    inline void AgentSuppressTip(const winrt::Windows::UI::Xaml::UIElement& el)
    {
        namespace atd = agent_tip_details;
        if (!el || el.ReadLocalValue(atd::TipTextProperty()) == winrt::Windows::UI::Xaml::DependencyProperty::UnsetValue())
        {
            return; // never tipped — nothing to silence, and no marker to keep
        }
        el.SetValue(atd::TipTextProperty(), winrt::box_value(winrt::hstring{}));
        auto& h = atd::Host();
        if (h.armed.get() == el)
        {
            // A pending open on THIS element would find the empty text and skip anyway; stopping it here just
            // keeps the shared one-shot from ticking for nothing.
            if (h.openTimer)
            {
                h.openTimer.Stop();
            }
            h.armed = nullptr;
        }
        AgentCloseTipOn(el); // an open tip on `el` closes now (and detaches the shared ToolTip from it)
    }

    // Show `tip` on `el` RIGHT NOW — the click-feedback twin of AgentSetTip (e.g. the summary panel's
    // session separator confirming "Copied the session id of the conversation below"). It records the text exactly like
    // AgentSetTip (wiring the hover handlers on first use), then opens the ONE shared tip on `el` with no
    // rest delay — or, when `el`'s tip is already showing, AgentSetTip has just swapped its content in
    // place. Everything else is the normal hover model: leaving `el` closes it, the next hover shows
    // whatever text `el` carries then (so a caller that wants its descriptive text back re-sets it on
    // PointerExited). All of OnOpenTimerTick's guards apply: an element no longer in the tree, an empty
    // text, or an element inside an active LocalTooltip scope (whose designated panel already shows the
    // text) never opens a floating tip. UI thread only. Never throws: a failed open is contained and
    // logged inside OnOpenTimerTick (Rule #18).
    //   el  — the element the tip belongs to (normally the one just clicked, so the pointer is over it).
    //   tip — the text to show; empty == no-op (AgentSetTip's contract).
    inline void AgentShowTipNow(const winrt::Windows::UI::Xaml::UIElement& el, const winrt::hstring& tip)
    {
        namespace atd = agent_tip_details;
        if (tip.empty())
        {
            return;
        }
        AgentSetTip(el, tip);
        auto& h = atd::Host();
        if (h.tip && h.openOwner == el)
        {
            return; // already open on el: AgentSetTip updated its content in place
        }
        // Arm el (ArmOpenTimer also CREATES the shared one-shot timer when nothing on this thread was ever
        // hovered — OnOpenTimerTick stops it unconditionally) and run the tick NOW instead of after the rest
        // delay: the tick is the single place that opens the shared tip, so every guard it carries applies.
        atd::ArmOpenTimer(el);
        atd::OnOpenTimerTick();
    }

    // Opt `el`'s AgentSetTip tooltip into an explicit PLACEMENT (else the shared near-pointer default).
    // Used by the summary panel's thin resize grips (Top) so the tip is offset ABOVE the bar instead of
    // popping over it — a mouse-placed tip on a 6px grip covered the target and blocked the drag. The tip
    // stays click-through (IsHitTestVisible(false)), so this only moves it out of the way. Read fresh at
    // open time, so the call order vs AgentSetTip does not matter (records only an attached-property value).
    inline void AgentSetTipPlacement(const winrt::Windows::UI::Xaml::UIElement& el,
                                     winrt::Windows::UI::Xaml::Controls::Primitives::PlacementMode placement)
    {
        el.SetValue(agent_tip_details::TipPlacementProperty(), winrt::box_value(static_cast<int32_t>(placement)));
    }

    // LocalTooltip (Agentmaster, AgentLocalTooltip.h): give `el`'s tip an explicit TITLE for when it
    // renders in a designated-area LocalTooltip panel. The panel auto-derives a title from the element
    // (its Header / string Content), so this is only for elements with none — or a misleading one. The
    // floating tip ignores it; read fresh at hover time, so call order vs AgentSetTip does not matter.
    inline void AgentSetTipTitle(const winrt::Windows::UI::Xaml::UIElement& el, const winrt::hstring& title)
    {
        el.SetValue(agent_tip_details::TipTitleProperty(), winrt::box_value(title));
    }

    // AgentSetTip + AgentSetTipTitle in ONE call — the LocalTooltip panel's "title + description"
    // shape written the way it renders (title first, then the text). The Settings cog needs neither
    // (its rows are labelled controls whose Header/Content the panel derives a title from), but the
    // Manager tab and the Sessions page are mostly GLYPH buttons (↻ / ⚙ / 👤), plain Borders (board
    // cards, table rows) and STATE-labelled toggles ("LOCAL", "1 month") — elements whose own label
    // is absent, a glyph, or the current *value* rather than the control's name — so nearly every
    // tip there names itself explicitly. Empty tip == no-op (AgentSetTip's contract): a title with
    // no text would never render (the panel routes on the text) and would leave a stale heading.
    inline void AgentSetTitledTip(const winrt::Windows::UI::Xaml::UIElement& el,
                                  const winrt::hstring& title,
                                  const winrt::hstring& tip,
                                  std::optional<std::chrono::milliseconds> openDelayOverride = std::nullopt)
    {
        if (tip.empty())
        {
            return;
        }
        AgentSetTip(el, tip, openDelayOverride);
        AgentSetTipTitle(el, title);
    }

    // Force-close every AgentSetTip tooltip under root — for hosts about to be HIDDEN
    // (Visibility toggles do NOT unload, so no Unloaded/watchdog close fires for a collapsed
    // page — and a collapsed host does not hide a popup) or Clear()ed synchronously before
    // a same-tick rebuild. Walks Panel children / Border.Child / Popup.Child /
    // ContentControl.Content — the last because ScrollViewer IS a ContentControl and the
    // pages mount their rows/detail hosts inside ScrollViewers.
    inline void AgentCloseTipsIn(const winrt::Windows::UI::Xaml::UIElement& root)
    {
        // A host about to be hidden also cancels any PENDING open (the armed one-shot): without
        // this, hovering an element and hiding its page within the open delay pops the tip over a
        // COLLAPSED element ~133 ms later (Visibility toggles keep IsLoaded true, so the tick's
        // liveness gate doesn't catch it). Unconditional on purpose — canceling a pending open is
        // always safe; the next pointer move over a tipped element re-arms (OnTipPointerMoved).
        {
            auto& h = agent_tip_details::Host();
            if (h.openTimer)
            {
                h.openTimer.Stop();
            }
            h.armed = nullptr;
        }
        AgentCloseTipOn(root);
        if (const auto panel = root.try_as<winrt::Windows::UI::Xaml::Controls::Panel>())
        {
            for (const auto& child : panel.Children())
            {
                AgentCloseTipsIn(child);
            }
        }
        else if (const auto border = root.try_as<winrt::Windows::UI::Xaml::Controls::Border>())
        {
            if (const auto child = border.Child())
            {
                AgentCloseTipsIn(child);
            }
        }
        else if (const auto popup = root.try_as<winrt::Windows::UI::Xaml::Controls::Primitives::Popup>())
        {
            if (const auto child = popup.Child())
            {
                AgentCloseTipsIn(child);
            }
        }
        else if (const auto content = root.try_as<winrt::Windows::UI::Xaml::Controls::ContentControl>())
        {
            if (const auto inner = content.Content())
            {
                if (const auto child = inner.try_as<winrt::Windows::UI::Xaml::UIElement>())
                {
                    AgentCloseTipsIn(child);
                }
            }
        }
    }
}
