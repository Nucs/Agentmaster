// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster: a COPY of a menu for a surface in ANOTHER window. Its one user is the notification card's right click,
// which shows the session's TAB menu on the card (NOTIFICATIONS.md §11.5 "The card's right click"; the user's "Right
// click should be exactly like on a tab", 2026-11-27, and "Add right-click exactly like rightclicking the tab, same menu
// context", 2026-11-28).
//
// WHY a copy, never the tab's menu itself (tools/xaml-menu-mirror-probe, measured 2026-11-28 on Windows 11 26200):
//   - a MenuFlyout takes the XamlRoot of the element it is attached to at the moment it is attached, so a tab's menu
//     belongs to its window before it ever opens. Setting another root then throws 0x8000FFFF "Cannot change XamlRoot
//     when it is already set": every right click on a card hit it in production 0.8.0.19;
//   - a menu element MOVED into another window's menu fails silently: a submenu line that once opened in its window
//     shows an empty submenu on the card, and no error is raised.
// So the copy is made of NEW elements. They carry the source's words, icons, enabled state, check marks, separators,
// submenus, accelerator words, tooltips and automation ids, and they own no action. A pick hands the SOURCE line to the
// caller, who invokes it (AgentInvokeMenuItem) through its automation peer once the copy has closed. The peer raises the
// source's own Click even while its menu is closed (the probe's stage B), so every action runs through the source menu's
// own handlers, exactly as a click there would.
// What the copy does not take: the source menu's own event handlers (its Opening, which the caller runs itself before
// copying, and the tab menu's Closed focus hand-back, which concerns the tab's window, not the card's), and a line kind
// none of the copied menus has (left out, never guessed).
// Header-only, UI thread only. Relies on the TerminalApp pch for the winrt XAML headers (Controls, Media,
// Automation.Peers).
#pragma once

#include <functional> // AgentMenuPick
#include <string>

#include <winrt/Windows.UI.Xaml.Automation.Provider.h> // IInvokeProvider / IToggleProvider: a source line invoked like a click

#include "AgentAutomation.h" // AgentSetAutomationId / AgentSetItemStatus / AgentSetAccessibleName: the copy keeps the e2e and screen-reader facts
#include "AgentCatchLog.h" // AgentLogCaughtException: every contained failure in hooks.log (Rule #18)
#include "AgentMenuHeaderClick.h" // AgentIsSubmenuHeaderClickable / AgentWireSubmenuHeaderClick: a clickable submenu line stays clickable
#include "AgentTipHelpers.h" // AgentSetTip / agent_tip_details::TipTextOf: the copy's tooltips, islands-safe

namespace winrt::TerminalApp::implementation
{
    // What a pick on the copy reports: the SOURCE line the picked copy stands for, never the copy's own element. Called
    // on the UI thread inside the copied line's Click (or a clickable submenu line's release) while the copy is still
    // closing, so it must only RECORD the pick: the caller runs it after the copy's Closed, one dispatcher tick later.
    // Throwing from it is contained (logged) by the copy's handler.
    using AgentMenuPick = std::function<void(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& source)>;

    namespace agent_menu_mirror_details
    {
        // The deepest submenu the copy follows. The copied menus nest two levels at most (Copy ▸ Transcript ▸, Filter ▸
        // Folder ▸); the bound only keeps a pathological source from recursing without end. A deeper level is left out.
        inline constexpr int kMaxDepth = 8;

        // A new icon element with the source icon's look, because an icon element can sit in one line only.
        // FontIcon: glyph, font family, and size / weight / style where the source set them (an unset one keeps the menu's
        // own); SymbolIcon: its symbol; BitmapIcon: its picture and monochrome flag. Any other kind (a PathIcon, whose
        // geometry cannot be shared) gets no copy, and the line still shows without an icon. The icon's own foreground is
        // copied where the source set one (a State line's dot wears the state's color); a brush is a shareable resource,
        // tied to no window.
        //   icon    - the source line's icon; null allowed.
        //   returns - the copy, or null (no icon, or a kind left out).
        //   throws  - what a XAML property read or write throws (winrt::hresult_error), std::bad_alloc; the copy's builder
        //             contains it.
        inline winrt::Windows::UI::Xaml::Controls::IconElement CopyIcon(const winrt::Windows::UI::Xaml::Controls::IconElement& icon)
        {
            using winrt::Windows::UI::Xaml::DependencyProperty;
            using namespace winrt::Windows::UI::Xaml::Controls;
            if (!icon)
            {
                return nullptr;
            }
            IconElement copy{ nullptr };
            if (const auto font = icon.try_as<FontIcon>())
            {
                FontIcon f;
                f.Glyph(font.Glyph());
                f.FontFamily(font.FontFamily());
                if (font.ReadLocalValue(FontIcon::FontSizeProperty()) != DependencyProperty::UnsetValue())
                {
                    f.FontSize(font.FontSize());
                }
                if (font.ReadLocalValue(FontIcon::FontWeightProperty()) != DependencyProperty::UnsetValue())
                {
                    f.FontWeight(font.FontWeight());
                }
                if (font.ReadLocalValue(FontIcon::FontStyleProperty()) != DependencyProperty::UnsetValue())
                {
                    f.FontStyle(font.FontStyle());
                }
                f.MirroredWhenRightToLeft(font.MirroredWhenRightToLeft());
                copy = f;
            }
            else if (const auto symbol = icon.try_as<SymbolIcon>())
            {
                SymbolIcon s;
                s.Symbol(symbol.Symbol());
                copy = s;
            }
            else if (const auto bitmap = icon.try_as<BitmapIcon>())
            {
                BitmapIcon b;
                b.UriSource(bitmap.UriSource());
                b.ShowAsMonochrome(bitmap.ShowAsMonochrome());
                copy = b;
            }
            else
            {
                return nullptr;
            }
            if (icon.ReadLocalValue(IconElement::ForegroundProperty()) != DependencyProperty::UnsetValue())
            {
                copy.Foreground(icon.Foreground());
            }
            return copy;
        }

        // The tooltip words of a source line: its AgentSetTip text first (the page's lines carry theirs there: the Filter
        // lines, the Filter line itself), else a ToolTipService tip that is a string or a ToolTip holding one (the tab's
        // own lines, set at the menu's build).
        //   line    - the source line.
        //   returns - the words, or "" for none.
        //   throws  - what a XAML property read throws (winrt::hresult_error); the copy's builder contains it.
        inline winrt::hstring TipTextOfLine(const winrt::Windows::UI::Xaml::UIElement& line)
        {
            if (auto text = agent_tip_details::TipTextOf(line); !text.empty())
            {
                return text;
            }
            const auto tip = winrt::Windows::UI::Xaml::Controls::ToolTipService::GetToolTip(line);
            if (!tip)
            {
                return {};
            }
            if (const auto toolTip = tip.try_as<winrt::Windows::UI::Xaml::Controls::ToolTip>())
            {
                return winrt::unbox_value_or<winrt::hstring>(toolTip.Content(), winrt::hstring{});
            }
            return winrt::unbox_value_or<winrt::hstring>(tip, winrt::hstring{});
        }

        // Copy what every kind of line shares onto its copy.
        //   - the tooltip, through the islands-safe AgentSetTip and never a ToolTip per element: this menu is rebuilt at every
        //     right click, and a per-element ToolTip on a rebuilt surface leaks until the process dies (CLAUDE.md Gotcha);
        //   - the automation id (the same one: the card is a window of its own, and the copy and the tab's menu are never open
        //     together), the item status ("checked" on a Filter line that is the whole filter), a name set by hand;
        //   - whether it is enabled: a grayed source line is a grayed copy, so a pick never meets a refusal.
        //   from    - the source line.
        //   to      - its copy.
        //   returns - nothing.
        //   throws  - what a XAML property read or write throws (winrt::hresult_error), std::bad_alloc; the copy's builder
        //             contains it.
        inline void CopyLineFacts(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase& from,
                                  const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase& to)
        {
            using winrt::Windows::UI::Xaml::DependencyProperty;
            using winrt::Windows::UI::Xaml::Automation::AutomationProperties;
            AgentSetTip(to, TipTextOfLine(from)); // an empty text is a no-op
            AgentSetAutomationId(to, std::wstring{ AutomationProperties::GetAutomationId(from) });
            AgentSetItemStatus(to, std::wstring{ AutomationProperties::GetItemStatus(from) });
            if (from.ReadLocalValue(AutomationProperties::NameProperty()) != DependencyProperty::UnsetValue())
            {
                AgentSetAccessibleName(to, std::wstring{ AutomationProperties::GetName(from) });
            }
            to.IsEnabled(from.IsEnabled());
        }

        // The first line of `line`'s submenu a user could pick: the first VISIBLE item (a check-mark line included),
        // separators and submenu lines skipped. It is the twin a clickable submenu line's copy clicks
        // (AgentIsSubmenuHeaderClickable's rule).
        //   line    - the source submenu line.
        //   returns - that item, or null when the submenu has none.
        //   throws  - what a XAML collection read throws (winrt::hresult_error); the copy's builder contains it.
        inline winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem FirstVisibleItem(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem& line)
        {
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

        // Fill a copied pickable line (a plain item or a check-mark line) from its source: its words, its icon, its accelerator
        // words (the dim right-hand column: a Filter line's folder path, a fork family's size), the shared facts, and its
        // click, which reports the SOURCE to `onPick`. The click holds the source WEAKLY (the tab owns it; a tab closed while
        // the copy is open makes the pick a no-op) and never the copy itself (C++/WinRT does not collect cycles).
        //   from    - the source line.
        //   to      - the new copy (a ToggleMenuFlyoutItem for a check-mark source: its check is copied by the caller).
        //   onPick  - the caller's recorder.
        //   returns - nothing.
        //   throws  - what a XAML property write or handler registration throws (winrt::hresult_error), std::bad_alloc; the
        //             copy's builder contains it.
        inline void CopyPickableLine(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& from,
                                     const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& to,
                                     const AgentMenuPick& onPick)
        {
            to.Text(from.Text());
            if (const auto icon = CopyIcon(from.Icon()))
            {
                to.Icon(icon);
            }
            if (const auto accelerator = from.KeyboardAcceleratorTextOverride(); !accelerator.empty())
            {
                to.KeyboardAcceleratorTextOverride(accelerator);
            }
            CopyLineFacts(from, to);
            to.Click([weakSource = winrt::make_weak(from), onPick](const winrt::Windows::Foundation::IInspectable&, const winrt::Windows::UI::Xaml::RoutedEventArgs&) {
                try
                {
                    if (const auto source = weakSource.get(); source && onPick)
                    {
                        onPick(source);
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the pick is lost (the menu closes; nothing runs), and the next right click tries again.
                    ::Agentmaster::AgentLogCaughtException(L"menu copy: a pick");
                }
            });
        }

        // Copy the source lines into `target`, recursively. A HIDDEN line is left out (it takes no room in the source either),
        // and a separator is a new separator. A submenu line is a new submenu line holding copies of its lines; one that
        // answers a click on itself (AgentIsSubmenuHeaderClickable: Deactivate ▸, the Filter menu's Folder ▸) gets the same
        // click on its copy, which picks the source's first visible line, grayed while that line is. A check-mark line is a
        // new check-mark line with the source's check. Any other item is a plain item; any other kind of line is left out.
        //   source   - the source lines (a menu's or a submenu line's Items).
        //   target   - the copy's lines to append to.
        //   copyRoot - the copy's root menu: a clickable submenu line hides it at its click (held weakly by the wiring).
        //   onPick   - the caller's recorder.
        //   depth    - how deep this level is (0 = the root); a level past kMaxDepth is left out.
        //   returns  - nothing.
        //   throws   - what a XAML read, write or registration throws (winrt::hresult_error), std::bad_alloc;
        //              AgentMirrorMenu contains it.
        inline void MirrorItems(const winrt::Windows::Foundation::Collections::IVector<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase>& source,
                                const winrt::Windows::Foundation::Collections::IVector<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase>& target,
                                const winrt::Windows::UI::Xaml::Controls::MenuFlyout& copyRoot,
                                const AgentMenuPick& onPick,
                                int depth)
        {
            using namespace winrt::Windows::UI::Xaml::Controls;
            if (depth > kMaxDepth)
            {
                return;
            }
            for (const auto& line : source)
            {
                if (!line || line.Visibility() != winrt::Windows::UI::Xaml::Visibility::Visible)
                {
                    continue;
                }
                if (line.try_as<MenuFlyoutSeparator>())
                {
                    target.Append(MenuFlyoutSeparator{});
                    continue;
                }
                if (const auto sub = line.try_as<MenuFlyoutSubItem>())
                {
                    MenuFlyoutSubItem copy;
                    copy.Text(sub.Text());
                    if (const auto icon = CopyIcon(sub.Icon()))
                    {
                        copy.Icon(icon);
                    }
                    CopyLineFacts(sub, copy);
                    MirrorItems(sub.Items(), copy.Items(), copyRoot, onPick, depth + 1);
                    if (AgentIsSubmenuHeaderClickable(sub))
                    {
                        if (const auto twin = FirstVisibleItem(sub))
                        {
                            const auto weakTwin = winrt::make_weak(twin);
                            AgentWireSubmenuHeaderClick(
                                copy,
                                copyRoot,
                                [weakTwin]() {
                                    // Read at each press, like the source line's own gate: "Deactivate Tab" is grayed for a
                                    // session that is already parked.
                                    const auto t = weakTwin.get();
                                    return t && t.IsEnabled();
                                },
                                [weakTwin, onPick]() {
                                    if (const auto t = weakTwin.get(); t && onPick)
                                    {
                                        onPick(t);
                                    }
                                },
                                L"menu copy: a clickable submenu line");
                        }
                    }
                    target.Append(copy);
                    continue;
                }
                if (const auto toggle = line.try_as<ToggleMenuFlyoutItem>())
                {
                    ToggleMenuFlyoutItem copy;
                    copy.IsChecked(toggle.IsChecked());
                    CopyPickableLine(toggle, copy, onPick);
                    target.Append(copy);
                    continue;
                }
                if (const auto item = line.try_as<MenuFlyoutItem>())
                {
                    MenuFlyoutItem copy;
                    CopyPickableLine(item, copy, onPick);
                    target.Append(copy);
                    continue;
                }
                // Another kind of line: none of the copied menus has one, so nothing is guessed for it.
            }
        }
    }

    // Build the copy of `source` for a surface in another window (the header comment says why). The caller gives the copy
    // its XamlRoot (still possible: it was never shown), shows it, and runs a recorded pick after its Closed.
    //   source  - the menu to copy, made ready first by its own preparation (for the tab menu, the same one its Opening runs:
    //             TerminalPage::_PrepareTabContextMenu), so the copy shows the lines the source would show now.
    //   onPick  - records a pick; see AgentMenuPick.
    //   returns - the copy; it is never shown here and holds no strong reference to `source` or its lines.
    //   throws  - what building the copy throws (winrt::hresult_error, std::bad_alloc). The caller contains it, and then shows
    //             no menu.
    inline winrt::Windows::UI::Xaml::Controls::MenuFlyout AgentMirrorMenu(const winrt::Windows::UI::Xaml::Controls::MenuFlyout& source, AgentMenuPick onPick)
    {
        winrt::Windows::UI::Xaml::Controls::MenuFlyout copy;
        // The source menu's own look, where it set one: a presenter style is a shareable resource, tied to no window.
        if (const auto style = source.MenuFlyoutPresenterStyle())
        {
            copy.MenuFlyoutPresenterStyle(style);
        }
        agent_menu_mirror_details::MirrorItems(source.Items(), copy.Items(), copy, onPick, 0);
        return copy;
    }

    // Invoke a SOURCE line the way a click does while its own menu is closed (tools/xaml-menu-mirror-probe, stage B): a
    // check-mark line through IToggleProvider (its Toggle flips the check and raises Click), any other line through
    // IInvokeProvider (its Invoke raises Click). The line's own Click handlers run, synchronously, inside this call.
    //   item    - the source line.
    //   returns - true when the line's Click was raised. False when the line is gone or disabled now (UI Automation would
    //             refuse it with UIA_E_ELEMENTNOTENABLED, so it is not tried), when it has no peer or pattern, or when the
    //             call failed (logged). The caller logs the outcome.
    //   throws  - nothing: a throw from the call, a Click handler's included, is logged (Rule #18) and answers false.
    inline bool AgentInvokeMenuItem(const winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem& item) noexcept
    {
        try
        {
            if (!item || !item.IsEnabled())
            {
                return false;
            }
            const auto peer = winrt::Windows::UI::Xaml::Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(item);
            if (!peer)
            {
                return false;
            }
            if (item.try_as<winrt::Windows::UI::Xaml::Controls::ToggleMenuFlyoutItem>())
            {
                // A check-mark line's peer offers no Invoke at all (the probe's B4): Toggle is its click.
                if (const auto toggle = peer.try_as<winrt::Windows::UI::Xaml::Automation::Provider::IToggleProvider>())
                {
                    toggle.Toggle();
                    return true;
                }
                return false;
            }
            if (const auto invoke = peer.try_as<winrt::Windows::UI::Xaml::Automation::Provider::IInvokeProvider>())
            {
                invoke.Invoke();
                return true;
            }
            return false;
        }
        catch (...)
        {
            // Rule #18. Recovery: the action did not run (or failed inside its own handler); the caller's log line says so.
            ::Agentmaster::AgentLogCaughtException(L"AgentInvokeMenuItem");
            return false;
        }
    }
}
