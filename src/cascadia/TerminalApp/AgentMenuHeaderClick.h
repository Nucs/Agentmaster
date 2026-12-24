// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster: a SUBMENU line that also answers a CLICK on itself, the one implementation behind three menus:
//   - the Filter menu's "Folder ▸" (a side panel card's and a tab's; SIDE_PANEL.md §2l "The Folder line's own click"):
//     the click picks the session's whole working folder with its subfolders;
//   - the session menu's "Deactivate ▸" (a side panel card, a board card, a tree row; AGENT_MANAGER.md *Deactivating
//     sessions*) and the tab menu's "Deactivate ▸" (TAB_STRIP.md *The tab menu*): the click parks that one tab, the same
//     as the submenu's "Deactivate Tab" (the user's request of 2026-11-14: "Deactivate-> should be clickable and not
//     only open menu. same as deactivate this tab", and their pick "Everywhere, tab strip too");
//   - the "Close ▸" right below it in the same two menus (AGENT_MANAGER.md *Closing sessions*): the click closes that one
//     tab, the same as "Close Tab" — inside the submenu in the session menu, right below the line in the tab menu —, so it
//     asks first where that item asks (the user's request of 2026-12-24: "in menu context, side menu, or really any
//     context, … I want the same for close tab").
// Header-only, UI thread only. Relies on the TerminalApp pch for the winrt XAML and input headers (the AgentTipHelpers.h
// idiom).
//
// WHY a helper: ⚠ a Windows.UI.Xaml MenuFlyoutSubItem raises NO Click. Its class handlers take the left press and, at the
// release, open the submenu, marking both events handled — and a class handler always runs before an instance handler
// of the same element. So the line watches the pointer itself, with handledEventsToo:
//   - a LEFT press on it, by a mouse or a pen, ARMS (when `canClick` agrees at that moment);
//   - the release of that button ON the line, while armed, CLICKS: the whole menu is hidden (MenuFlyout::Hide takes the
//     submenu the item just opened at this release with it) and `onClick` runs;
//   - leaving the line or a cancelled pointer DISARMS, and every release ends the arm, so a press that began on another
//     line never clicks here, and a release off the line's bounds (a pointer the item may have captured reports there
//     too) does not click either. NOT a lost capture: an item that captured the pointer would lose the capture as it
//     handles the release — before our release handler — and a disarm there would eat every click.
// What stays the item's own: RESTING on the line (its hover delay opens the submenu), the KEYBOARD (Enter, Space and →
// open the submenu) and a finger's TAP (a finger cannot hover, so the tap is its only way into the submenu: a touch press
// never arms). Both still reach the click's action through its TWIN, an ordinary line of the same menu: the submenu's
// first line, or the line the wiring names (the tab menu's "Close tab", right below its "Close ▸").
// A wired line is MARKED with that twin (AgentSubmenuHeaderClickMark), so a copy of its menu shown in another window — the
// notification card's right click, AgentMenuMirror.h — can wire its own copy of the line the same way.
#pragma once

#include <functional>
#include <memory> // std::shared_ptr — the arm flag shared by the line's handlers
#include <utility> // std::exchange — every release ends the arm

// The pch pulls the Xaml SUB-namespaces but not these two, which the marker's attached-property registration needs (the
// AgentTipHelpers.h idiom): the base namespace header defines PropertyMetadata and DependencyProperty's statics, Interop
// defines xaml_typename.
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Interop.h>

#include "AgentCatchLog.h" // AgentLogCaughtException — a contained failure stays diagnosable in hooks.log (Rule #18)

// The mark AgentWireSubmenuHeaderClick puts on every line it wires: "a click on this line itself does something", and which
// ordinary menu line does the SAME thing — the line's TWIN. The original click cannot be read back (it lives in the four
// handlers' closures), so a copy of the menu (AgentMenuMirror.h) runs the twin instead (AgentSubmenuHeaderClickTwin).
// An opaque object, never the twin element itself as the property's value: XAML then never meets one line of a menu as
// another line's property value. It is the recipe of WinUI's own ItemsRepeater, which keeps its per-element
// VirtualizationInfo in an attached property this way.
struct AgentSubmenuHeaderClickMark : winrt::implements<AgentSubmenuHeaderClickMark, winrt::Windows::Foundation::IInspectable>
{
    // Record the twin named at the wiring.
    //   named  - that line; null = none was named (the submenu's first visible line is the twin then).
    //   throws - what taking a weak reference to a live element throws (winrt::hresult_error); the wiring's caller
    //            contains it.
    explicit AgentSubmenuHeaderClickMark(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& named) :
        hasNamedTwin{ named != nullptr },
        namedTwin{ winrt::make_weak(named) }
    {
    }

    // Whether the wiring named a twin. Kept apart from the reference, so a named twin that is GONE is never mistaken for
    // "none named": falling back to the first line then would run another action (AgentSubmenuHeaderClickTwin).
    const bool hasNamedTwin;
    // The named twin, held WEAKLY (null when none was named): the menu owns its lines, and a strong reference here could
    // close a cycle through the twin's own handlers, which C++/WinRT never frees.
    const winrt::weak_ref<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem> namedTwin;
};

// The attached property that holds a wired line's AgentSubmenuHeaderClickMark; null (its default) on every other line.
// Registered ONCE per process (a thread-safe function-local static, AgentTipHelpers.h's recipe; the "Agentmaster*" name
// cannot collide with anything the framework registers). A plain property-store value: setting it creates no framework-side
// registration, and it is released with the line.
// ⚠ Nothing but AgentWireSubmenuHeaderClick may set it: a reader takes the value for an AgentSubmenuHeaderClickMark without
// a check.
//   returns - the attached property. Throws what DependencyProperty::RegisterAttached throws (winrt::hresult_error) on the
//             first call only; every caller sits on a contained path.
inline winrt::Windows::UI::Xaml::DependencyProperty AgentSubmenuHeaderClickProperty()
{
    static const auto prop = winrt::Windows::UI::Xaml::DependencyProperty::RegisterAttached(
        L"AgentmasterSubmenuHeaderClick",
        winrt::xaml_typename<winrt::Windows::Foundation::IInspectable>(),
        winrt::xaml_typename<winrt::Windows::UI::Xaml::FrameworkElement>(),
        winrt::Windows::UI::Xaml::PropertyMetadata{ nullptr });
    return prop;
}

// The ordinary line of the menu whose click does what a click on `line` itself does: what a COPY of the menu
// (AgentMenuMirror.h) runs for a click on its copy of `line`. It is the twin named at the wiring (the tab menu's "Close ▸"
// names "Close tab"); with none named, the submenu's first VISIBLE item (a check-mark line included; separators and submenu
// lines skipped), which is the click's own action for every line wired without a name: "Deactivate Tab", "Close Tab", the
// Filter menu's whole working folder.
//   line    - the submenu line; null allowed.
//   returns - that line. Null for a line nobody wired, for a submenu with no visible item, for a named twin that is gone,
//             and when a read failed (logged): the copy must then keep a plain submenu line. ⚠ A named twin that is gone
//             never falls back to the first line, which does something else ("Close tabs to the left"). Throws nothing.
inline winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem AgentSubmenuHeaderClickTwin(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem& line) noexcept
{
    try
    {
        // `value` keeps the mark alive while it is read below.
        const auto value = line ? line.GetValue(AgentSubmenuHeaderClickProperty()) : nullptr;
        if (!value)
        {
            return nullptr;
        }
        const auto mark = winrt::get_self<AgentSubmenuHeaderClickMark>(value);
        if (mark->hasNamedTwin)
        {
            return mark->namedTwin.get();
        }
        for (const auto& child : line.Items())
        {
            if (child && child.Visibility() == winrt::Windows::UI::Xaml::Visibility::Visible)
            {
                if (const auto item = child.try_as<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem>())
                {
                    return item;
                }
            }
        }
        return nullptr;
    }
    catch (...)
    {
        // Rule #18. Recovery: "no twin" — the copied line only opens its submenu, like a plain one.
        ::Agentmaster::AgentLogCaughtException(L"AgentSubmenuHeaderClickTwin");
        return nullptr;
    }
}

// Make `line` answer a mouse or pen click on itself with `onClick`, keeping its submenu (see the header comment).
//   line       - the submenu line (its Text, Icon and Items are the caller's; nothing of them is touched).
//   rootMenu   - the right-click menu the line sits in (directly or through submenus): hidden at a click. Held WEAKLY:
//                the menu owns the line through its Items, and a strong capture would be a reference cycle that
//                C++/WinRT never frees (the whole menu would leak).
//   canClick   - asked at each PRESS (so it reads the state of that moment, e.g. "Deactivate Tab" grayed for a dormant
//                session): false = the press does not arm, and the line is a plain submenu for that press. Empty = always.
//                Called on the UI thread; a throw is contained (logged, not armed).
//   onClick    - the click's action, run on the UI thread right after the menu was hidden, inside the release's input
//                handler: it must not change the visual tree or open a dialog there — defer that work one dispatcher
//                tick (every caller does, as its menu items do). A throw is contained and logged.
//   logContext - the line's name for the [exc] lines a contained failure writes (a static string, e.g. "tab menu: the
//                Deactivate line"; never null).
//   twin       - the ordinary line of the same menu whose click does exactly what `onClick` does; a copy of the menu runs
//                it for a click on its copy of `line` (AgentSubmenuHeaderClickTwin). Held weakly. Null (the default) = the
//                submenu's first visible line is that twin. ⚠ Name it whenever that first line does something ELSE, or the
//                copy runs the wrong one: the tab menu's "Close ▸" starts with "Close tabs to the left".
// Returns nothing. Throws what marking the line and registering the four handlers throws (winrt::hresult_error,
// std::bad_alloc); the caller's menu build contains it. The handlers capture the flag, the two functions, the weak menu and
// the context — never `line` (each handler reads it as its sender) — so they can never keep the line or the menu alive.
inline void AgentWireSubmenuHeaderClick(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem& line,
                                        const winrt::Windows::UI::Xaml::Controls::MenuFlyout& rootMenu,
                                        std::function<bool()> canClick,
                                        std::function<void()> onClick,
                                        const wchar_t* logContext,
                                        const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& twin = nullptr)
{
    using winrt::Windows::Foundation::IInspectable;
    using winrt::Windows::UI::Xaml::FrameworkElement;
    using winrt::Windows::UI::Xaml::UIElement;
    using winrt::Windows::UI::Xaml::Input::PointerEventHandler;
    using winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs;

    const auto armed = std::make_shared<bool>(false);
    const auto weakMenu = winrt::make_weak(rootMenu);

    // The mark first (AgentSubmenuHeaderClickTwin reads it): a copy of this menu in another window wires its own copy of the
    // line to the twin.
    line.SetValue(AgentSubmenuHeaderClickProperty(), winrt::make<AgentSubmenuHeaderClickMark>(twin));

    // THE PRESS: decides afresh whether this press may click.
    line.AddHandler(
        UIElement::PointerPressedEvent(),
        winrt::box_value(PointerEventHandler{ [armed, canClick, logContext](const IInspectable& sender, const PointerRoutedEventArgs& e) {
            *armed = false;
            try
            {
                const auto element = sender.try_as<UIElement>();
                if (!element || e.Pointer().PointerDeviceType() == winrt::Windows::Devices::Input::PointerDeviceType::Touch)
                {
                    return; // a finger's tap opens the submenu: the item's own way, untouched
                }
                if (!e.GetCurrentPoint(element).Properties().IsLeftButtonPressed())
                {
                    return; // a right or middle press: never a click
                }
                if (canClick && !canClick())
                {
                    return; // the caller says no click now (e.g. nothing to deactivate): a plain submenu
                }
                *armed = true;
            }
            catch (...)
            {
                // Not armed: the release opens the submenu, the item's own behavior. Recorded (Rule #18).
                ::Agentmaster::AgentLogCaughtException(logContext);
            }
        } }),
        true /* handledEventsToo: the item marks its press handled */);

    // THE RELEASE: the click, when this line's own left press armed it and the pointer is still on the line.
    line.AddHandler(
        UIElement::PointerReleasedEvent(),
        winrt::box_value(PointerEventHandler{ [armed, weakMenu, onClick, logContext](const IInspectable& sender, const PointerRoutedEventArgs& e) {
            if (!std::exchange(*armed, false))
            {
                return; // no press of ours began on this line (another line's press, a finger, a right button, a "no")
            }
            try
            {
                const auto element = sender.try_as<FrameworkElement>();
                if (!element)
                {
                    return;
                }
                const auto point = e.GetCurrentPoint(element);
                if (point.Properties().PointerUpdateKind() != winrt::Windows::UI::Input::PointerUpdateKind::LeftButtonReleased)
                {
                    return; // another button let go while the left one is still down: not the click
                }
                const auto at = point.Position();
                if (at.X < 0 || at.Y < 0 || at.X >= element.ActualWidth() || at.Y >= element.ActualHeight())
                {
                    return; // let go off the line: no click
                }
                // The whole menu closes at once, like a menu item's click closes it — with the submenu the item opened at
                // this very release (a menu's close takes its open submenus with it).
                if (const auto menu = weakMenu.get())
                {
                    menu.Hide();
                }
                if (onClick)
                {
                    onClick();
                }
            }
            catch (...)
            {
                // The click is lost (the menu may stay open, its submenu shown); the next click tries again. Recorded.
                ::Agentmaster::AgentLogCaughtException(logContext);
            }
        } }),
        true /* handledEventsToo: the item marks its release handled (it opens the submenu there) */);

    // THE DISARMS, each its own handler object. Assigning a bool cannot throw, so neither needs a catch.
    line.AddHandler(
        UIElement::PointerExitedEvent(),
        winrt::box_value(PointerEventHandler{ [armed](const IInspectable&, const PointerRoutedEventArgs&) { *armed = false; } }),
        true /* handledEventsToo: the item handles its exit (its hover delay) */);
    line.AddHandler(
        UIElement::PointerCanceledEvent(),
        winrt::box_value(PointerEventHandler{ [armed](const IInspectable&, const PointerRoutedEventArgs&) { *armed = false; } }),
        true /* handledEventsToo */);
}
