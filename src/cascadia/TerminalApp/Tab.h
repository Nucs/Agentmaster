// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.
// Modifications (c) 2026 Eli Belash (Agentmaster), licensed under AGPL-3.0-or-later. See LICENSE.

#pragma once
#include "Pane.h"
#include "ColorPickupFlyout.h"
#include "Tab.h"
#include "Tab.g.h"
#include "AgentSessionToolTip.h" // Agentmaster (tab tooltip): the rich session tooltip's lifecycle — one host per tab (shared with the side-panel cards)

// fwdecl unittest classes
namespace TerminalAppLocalTests
{
    class TabTests;
};

namespace winrt::TerminalApp::implementation
{
    struct Tab : TabT<Tab>
    {
    public:
        Tab(std::shared_ptr<Pane> rootPane);

        // Called after construction to perform the necessary setup, which relies on weak_ptr
        void Initialize();

        winrt::Microsoft::Terminal::Control::TermControl GetActiveTerminalControl() const;
        winrt::Microsoft::Terminal::Settings::Model::Profile GetFocusedProfile() const noexcept;
        winrt::TerminalApp::IPaneContent GetActiveContent() const;

        void Focus(winrt::Windows::UI::Xaml::FocusState focusState);

        void Scroll(const int delta);

        std::shared_ptr<Pane> DetachRoot();
        std::shared_ptr<Pane> DetachPane();
        void AttachPane(std::shared_ptr<Pane> pane);

        // Agentmaster (DEACTIVATE == the window-restored state): give one leaf of this tab brand-new content —
        // `donor`'s (Pane::AdoptContentFrom) — while the tab and the pane stay exactly as they are: same tab
        // object, strip position, title, color, tags, menu, pane id, split position, active pane. The old
        // content is CLOSED (its control and its ConPTY). The tab's own subscriptions to its contents (title,
        // taskbar progress, tab color, connection state, read-only, focus, bell, restart, notification, and
        // the broadcast handlers) are taken off the old content BEFORE it closes — they must not react to
        // the close — and put on the new one after; then everything the tab derives from its contents is
        // refreshed (title, progress, the connection-closed mark, read-only, tab color, menu states) without
        // raising ActivePaneChanged, because the active pane did not change. Deactivate uses this to put a
        // NEVER-INITIALIZED control in a session's pane — the state a window-restored tab is created in.
        // UI thread only.
        //   target  — the LEAF pane of THIS tab whose content is replaced.
        //   donor   — a LEAF pane that holds the new content (TerminalPage::_MakePane); left contentless.
        //   returns — false, with nothing changed, when target is not a leaf of this tab or the donor is
        //             unusable; true once the new content is hosted and wired.
        //   throws  — whatever Pane::AdoptContentFrom or the handler re-attach throw (XAML/WinRT errors);
        //             the caller contains it.
        bool ReplacePaneContent(const std::shared_ptr<Pane>& target, const std::shared_ptr<Pane>& donor);

        void AttachColorPicker(winrt::TerminalApp::ColorPickupFlyout& colorPicker);

        std::pair<std::shared_ptr<Pane>, std::shared_ptr<Pane>> SplitPane(winrt::Microsoft::Terminal::Settings::Model::SplitDirection splitType,
                                                                          const float splitSize,
                                                                          std::shared_ptr<Pane> newPane);

        void ToggleSplitOrientation();
        void UpdateIcon(const winrt::hstring& iconPath, const winrt::Microsoft::Terminal::Settings::Model::IconStyle iconStyle);
        void HideIcon(const bool hide);

        void ShowBellIndicator(const bool show);
        void ActivateBellIndicatorTimer();

        float CalcSnappedDimension(const bool widthOrHeight, const float dimension) const;
        std::optional<winrt::Microsoft::Terminal::Settings::Model::SplitDirection> PreCalculateCanSplit(winrt::Microsoft::Terminal::Settings::Model::SplitDirection splitType,
                                                                                                        const float splitSize,
                                                                                                        winrt::Windows::Foundation::Size availableSpace) const;

        bool ResizePane(const winrt::Microsoft::Terminal::Settings::Model::ResizeDirection& direction);
        bool NavigateFocus(const winrt::Microsoft::Terminal::Settings::Model::FocusDirection& direction);
        bool SwapPane(const winrt::Microsoft::Terminal::Settings::Model::FocusDirection& direction);
        bool FocusPane(const uint32_t id);

        void UpdateSettings(const winrt::Microsoft::Terminal::Settings::Model::CascadiaSettings& settings);
        // Agentmaster (tab sizing): re-derive ONLY the rename box's width ceiling from the effective tab
        // width mode (Terminal's setting, or the cog's GetTabWidthModeOverride). Called per tab when the
        // cog's override changes — UpdateSettings would do it too, but also re-pushes every pane's settings.
        // UI thread. Never throws (the underlying derive CATCH_LOGs).
        void RefreshHeaderRenamerMaxWidth();
        void UpdateTitle();

        void Close();
        void Shutdown();
        void ClosePane();

        void SetTabText(winrt::hstring title);
        winrt::hstring GetTabText() const;
        void ResetTabText();
        void ActivateTabRenamer();

        // Agentmaster (tab tooltip): a rich, session-aware hover tooltip pushed by TerminalPage — its
        // registry observer (a managed Claude/Codex session) or its activity probe (an unmanaged tab).
        // TerminalPage builds the WHOLE tooltip body as a XAML element (a dark, summary-style card — see
        // TerminalPage::_PushSessionToolTipCard) since it owns the SessionInfo + registry; the Tab just
        // HOSTS it. While set it REPLACES the default title+keychord tooltip. The lifecycle itself (the ONE
        // framework-managed ToolTip, closed-only Content swaps, the recycle detach + Loaded re-attach, the
        // hover/wheel hooks) lives in the shared AgentSessionToolTipHost (AgentSessionToolTip.h) — the side
        // panel's session cards run the same host — and the members below forward to this tab's instance.
        //   SetAgentToolTip — host a freshly built card. `signature` is a cheap content fingerprint: an
        //     identical push is a no-op (no re-host). `swapWhileOpen` is a ONE-SHOT escape from the "Content
        //     only while closed" rule for the async summary-body arrival — the one moment the hovering user
        //     WANTS the open card to update. Throws whatever the host's XAML calls throw (callers contain it).
        //   ClearAgentToolTip — drop the card and revert to the default title+keychord tooltip; a no-op when
        //     none was set. UI thread only, like every member here.
        void SetAgentToolTip(winrt::Windows::UI::Xaml::UIElement content, winrt::hstring signature, bool swapWhileOpen = false);
        void ClearAgentToolTip();
        winrt::hstring AgentToolTipSig() const noexcept { return _agentToolTipHost ? _agentToolTipHost->Sig() : winrt::hstring{}; } // Agentmaster (lazy tooltip): the hosted content's fingerprint ("" when none) — lets a per-tick producer SKIP building a card that would only be sig-discarded
        bool AgentToolTipAttached() const noexcept { return _agentToolTipHost && _agentToolTipHost->Attached(); } // Agentmaster: is a ToolTip currently ATTACHED to this tab? An owner recycle detaches + nulls it (crash #4), and a tooltip that is not attached cannot open — ToolTipService only starts watching the owner's hover when it is attached (RegisterToolTip)
        bool AgentToolTipOpen() const noexcept { return _agentToolTipHost && _agentToolTipHost->Open(); } // Agentmaster: is the rich card CURRENTLY on screen? A safe READ of IsOpen (invariant 2 forbids WRITING it) — the page needs it to keep its wheel-scroll state in lockstep with the card that is actually hosted, and to not yank a reader back to the top when PointerEntered re-fires mid-hover
        bool AgentToolTipHoverWired() const noexcept { return _agentToolTipHost && _agentToolTipHost->HoverWired(); } // Agentmaster (lazy tooltip): cheap already-armed probe so per-tick callers skip even the callback construction
        bool EnsureAgentToolTipHoverHook(std::function<void()> onHoverBuild, AgentSessionToolTipHost::WheelCallback onWheel = nullptr); // Agentmaster (lazy tooltip): wire (once) the owner TabViewItem's PointerEntered -> the page's build-now callback (after a closed-only re-anchor to the tab's current bounds), and its PointerWheelChanged -> the page's card-scroll callback (WHEEL SCROLL, source Owner); the same callback also gets the notches that land on the open card itself (source Card — the card is hit-testable, and Windows keeps it open while the pointer rests on it); returns true only the ONE time it wires (the caller's arm-build cue), false when already wired or the TabViewItem is missing
        // Agentmaster (tab tooltip): this tab's rich-tooltip host, created on first use with the TabViewItem as
        // its owner ("item" wheel-log label, "Tab" exception context — the historical names). The page's shared
        // card push (_PushSessionToolTipCard) writes to it directly; it is the SAME object the forwarders above
        // use, so the two paths can never disagree. Never null after the call. UI thread only.
        //   returns — the host (shared: a caller may hold it, but must use it on this tab's UI thread only).
        //   throws  — std::bad_alloc on the first call's allocation; nothing else.
        const std::shared_ptr<AgentSessionToolTipHost>& AgentToolTipHost();

        std::optional<winrt::Windows::UI::Color> GetTabColor();
        std::optional<winrt::Windows::UI::Color> GetRuntimeTabColor() const noexcept { return _runtimeTabColor; } // Agentmaster: the user-chosen override (drives per-dir color sync)
        // Agentmaster (tab color modes — NoColor/"Remove colors"): the color persistence should
        // record for this tab — the LIVE runtime color, or (while the NoColor mode has it
        // suspended) the PARKED one, so a save taken while "Remove colors" is active persists the
        // color the tab HAD instead of voiding it. BuildStartupActions applies the same fold for a
        // shell tab's setColor action; this accessor's other reader, the retired Manager tab's
        // per-window color capture, went away with that tab (it is kept as the one public form of the
        // fold). Visual reads (GetTabColor) deliberately do NOT see the parked color.
        std::optional<winrt::Windows::UI::Color> GetPersistableTabColor() const noexcept { return _runtimeTabColor ? _runtimeTabColor : _suspendedTabColor; }
        void SetTabColorSuspended(bool suspended); // Agentmaster (NoColor): park/restore the runtime color — shed the visual, KEEP the value for persistence; raises no TabColorChanged
        void SetRuntimeTabColor(const winrt::Windows::UI::Color& color);
        void ResetRuntimeTabColor();
        // Agentmaster (PENDING_INPUT.md): the tab's CURRENT effective header background — what actually
        // renders behind the header content right now, which SHIFTS with the selected/unselected state.
        // Mirrors _ApplyTabColorOnUIThread exactly: a SELECTED tab shows the full tab color; a DESELECTED
        // tab shows it at 30% opacity, both layered over the tab-row color (so the effective lightness
        // matches what's drawn). With no custom tab color it falls back to `fallbackSource` (the session's
        // per-dir color) over the row. The pending "3 dots" contrast-pick reads this so the dots stay
        // legible whether the tab is focused or not (an unfocused colored tab is far darker than its full
        // color). UI thread only; read-only.
        winrt::Windows::UI::Color CurrentEffectiveTabBackground(const winrt::Windows::UI::Color& fallbackSource);

        void UpdateZoom(std::shared_ptr<Pane> newFocus);
        void ToggleZoom();
        bool IsZoomed();
        void EnterZoom();
        void ExitZoom();

        std::vector<Microsoft::Terminal::Settings::Model::ActionAndArgs> BuildStartupActions(BuildStartupKind kind) const;

        int GetLeafPaneCount() const noexcept;

        void TogglePaneReadOnly();
        void SetPaneReadOnly(const bool readOnlyState);
        void ToggleBroadcastInput();

        std::shared_ptr<Pane> GetActivePane() const;
        winrt::TerminalApp::TaskbarState GetCombinedTaskbarState() const;

        std::shared_ptr<Pane> GetRootPane() const { return _rootPane; }
        std::vector<uint32_t> GetMruPanes() const { return _mruPanes; }

        winrt::TerminalApp::TerminalTabStatus TabStatus()
        {
            return _tabStatus;
        }

        // Agentmaster (accessibility, E2E_TESTING.md §6.3, 2026-10-23): the managed session this tab hosts, as UI
        // Automation sees it. TerminalPage::_SetTabAgentDot calls it with every dot it paints, so the two never
        // disagree: the TabViewItem's AutomationId becomes `am.tab.<key>` (AgentAutomation.h) and its ItemStatus starts
        // with the state word; _UpdateAgentItemStatus then appends the facets the header shows (TabStatus: not started,
        // unread, unsent draft, favorite, cache warm, the Agent Manager page's selection pill, the tags). Before, the
        // tab item carried only its title: the state, the pill (MGR-05) and the unread ring were pixels.
        //   sessionId - the session the tab hosts; "" = none (a shell tab, an observed claude, a dead session): the
        //               id is cleared, so XAML's default (none) applies.
        //   stateWord - AgentStateWord of its state, "observed" for a classified-but-unmanaged tab, "" = no dot.
        // Change-gated (equal values write nothing). UI thread only. Throws what a XAML property write throws.
        void SetAgentAutomationSession(std::wstring_view sessionId, std::wstring_view stateWord);

        // Agentmaster (AI_TITLES.md §13; the user's pick of 2026-12-24, "The title pulses"): pulse this tab's title while the AI
        // writes a new one for its session (TabHeaderControl::SetTitlePulse), and say so in the tab's item status, where a pulse
        // cannot be seen. The page pushes both ends of the job (TerminalPage::_ApplyAiRetitlePulses).
        //   writing - a new title for this tab's session is being written now.
        // Change-gated. UI thread only. Never throws: a failure is logged (Rule #18) and the title stands still.
        void SetAgentTitleWriting(bool writing) noexcept;

        void SetDispatch(const winrt::TerminalApp::ShortcutActionDispatch& dispatch);

        // Agentmaster: reservedLeading = how many pinned, non-bulk-closable tabs occupy the front of
        // the strip — they must not count as closable neighbors when enabling "Close tabs to the left"
        // / "Close other tabs". 0 today: the pinned Manager tab (the one that counted) is now a page
        // behind the tab strip's Home button.
        void UpdateTabViewIndex(const uint32_t idx, const uint32_t numTabs, const uint32_t reservedLeading = 0);
        void SetActionMap(const Microsoft::Terminal::Settings::Model::IActionMapView& actionMap);

        void ThemeColor(const winrt::Microsoft::Terminal::Settings::Model::ThemeColor& focused,
                        const winrt::Microsoft::Terminal::Settings::Model::ThemeColor& unfocused,
                        const til::color& tabRowColor);

        Microsoft::Terminal::Settings::Model::TabCloseButtonVisibility CloseButtonVisibility();
        void CloseButtonVisibility(Microsoft::Terminal::Settings::Model::TabCloseButtonVisibility visible);

        void SetAgentCopyMenuVisible(bool visible, bool isCodex); // Agentmaster: show/hide the "Copy >" session-field submenu AND the "Show Transcript" item below it (managed agent-session tabs only; page-driven at flyout-open). isCodex (meaningful only when visible) offers ONLY the matching launch-CLI item — Codex CLI for a Codex session, Claude CLI otherwise — never both
        void SetAgentMarkUnreadVisible(bool visible); // Agentmaster: show/hide the "Mark Unread" item (managed agent-session tabs only; page-driven at flyout-open)
        void SetAgentOpenInExplorerVisible(bool visible); // Agentmaster: show/hide the "Open In Explorer" item (managed agent-session tabs only; page-driven at flyout-open) — opens the session's EFFECTIVE work dir (inferred → cwd), reusing the overlay's Open Path action
        void SetAgentTriageMoveState(bool visible, bool toIdle, bool fromError); // Agentmaster (Waiting-for-you + Error triage): show/hide the status-adaptive "Move to Idle/Done" / "Move to Waiting-for-you" item + set its label/icon by direction (toIdle == this session is Waiting-for-you OR Error, so offer the demote — fromError picks the error-dismissal tooltip; else it is Idle/Done, so offer the plain promote). Managed agent-session tabs only; page-driven at flyout-open
        void SetAgentFavoriteState(bool visible, bool isFavorite); // Agentmaster (FAVORITES.md): show/hide the "Favorite"/"Unfavorite" item + set its label by the session's current star (managed agent-session tabs only; page-driven at flyout-open)
        void SetAgentTagVisible(bool visible); // Agentmaster (bookmark tags): show/hide the "Tag" item (managed agent-session tabs only; page-driven at flyout-open, like Favorite)
        // Agentmaster (AI_TITLES.md §13; the user's request of 2026-12-24): show or hide "Rename Automatically" right under
        // "Rename tab (F2)", and gray it. Page-driven at flyout-open, like SetAgentNoteState (which has the reason the tooltip and
        // the AutomationId, am.tabmenu.autorename, are given here and not at the build).
        //   visible - true only on a tab hosting a managed CLAUDE session: a title is written from a Claude Code conversation.
        //   enabled - false while a new title for the session is being written already (a click would do nothing). Ignored while
        //             hidden.
        // UI thread only. Throws what a XAML property write throws (winrt::hresult_error), as every sibling setter does.
        void SetAgentAutoRenameState(bool visible, bool enabled);
        // Agentmaster (SESSION_NOTES.md §3a): show or hide the "Set Note… (F3)" item right under "Rename tab (F2)", and pick its
        // label from the session's note — "Edit Note… (F3)" once one exists, so the menu says what a click will do. Page-driven
        // at flyout-open (the page owns the SessionStore read), like SetAgentFavoriteState. Also gives the item its tooltip and
        // its AutomationId (am.tabmenu.note) there, through the islands-safe AgentSetTip: a tab whose menu never opens carries
        // neither (per-tab XAML is multiplied by the fleet).
        //   visible - true only on a tab hosting a managed Claude / Codex session (a shell tab has no session to hold a note).
        //   hasNote - the session has a note now (the label's choice); ignored while hidden.
        // UI thread only. Throws what a XAML property write throws (winrt::hresult_error) — the Opening handler that calls it
        // runs inside the framework's event dispatch, as every sibling setter does.
        void SetAgentNoteState(bool visible, bool hasNote);
        // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"; the user's request of 2026-11-14: "The filter, support that
        // for the top tabs bar right click menu context, place below Tags. The filter from top bar works exactly like filter
        // in card sidemenu menu items"): the "Filter ▸" line right under "Tags". The tab builds it EMPTY and collapsed with
        // its menu; the page fills it, shows it or hides it at every open (TerminalPage::_SidePanelFillTabFilterMenu, from
        // the flyout's Opening: a managed session tab only, like Tags), because its lines are the session's facts and the
        // side panel's filter as they are at that moment — the tab knows neither.
        //   returns - the line (a member: the same object from the menu's first build on), or NULL while the menu has never
        //             been built (PRESSURE_POINTS.md item 4: the menu is built at its first open) - every caller checks.
        //   throws  - nothing (a projected object's copy only adds a reference).
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem AgentFilterSubMenu() const noexcept;
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): builds this tab's right-click menu the first time it is needed,
        // and never again. Until then the tab holds only an EMPTY MenuFlyout (its ContextFlyout, so the right click, the
        // menu key and Shift+F10 still open it): on the 1,193-tab production window the ~70 lines, their 45 ToolTips and
        // ~50 member items were ~245 KB of XAML per tab (≈290 MB), built at every tab's creation for menus almost never
        // opened. Called by the flyout's own Opening and FIRST by TerminalPage::_PrepareTabContextMenu (the page's Opening
        // and the notification card's copy of the menu), so the build always precedes the page's line updates whatever
        // order XAML raises the two Opening handlers in. After the build it applies what was recorded while the menu did
        // not exist: the color picker's gray, the pane-dependent items, the index-dependent grays, Close Pane's visibility.
        // Footgun: a tab's first open pays the build (~70 lines, a few ms); every member item is NULL before it, so any
        // new code that touches a menu item outside the build or _PrepareTabContextMenu must check for null.
        //   returns - nothing. UI thread.
        //   throws  - nothing: a failed build is logged, its half-built lines are removed, and the next open tries again.
        void EnsureContextMenu() noexcept;
        void SetAgentActivateVisible(bool visible); // Agentmaster (eager-init): show/hide the "Activate Tab" item (shown only when this tab's managed session is DORMANT — its claude hasn't started; page-driven at flyout-open from ConnectionState())
        void SetAgentDeactivateState(bool visible, bool thisTabDormant); // Agentmaster (deactivate): show/hide the "Deactivate ▸" submenu (managed, NON-adopted session tabs only; page-driven at flyout-open) + gray its "Deactivate Tab" item while THIS session is already dormant (nothing running to stop — "Activate Tab" is the offered verb then; the batch items do not follow it, because OTHER tabs may be running — the strip-position ones are gated by tab index in _EnableMenuItems instead)
        // Agentmaster (deactivate — "Deactivate All Idle Tabs"): gray that item of the "Deactivate ▸" submenu while no window
        // holds a tab it would park, so it is never a silent no-op; the page decides at flyout-open
        // (TerminalPage::_AnyStateTabToDeactivate(Idle): its _StateTabsToDeactivate — Idle, live, ours, not adopted, running,
        // not mid-delivery — and, when this window has none, its _StateSessionsElsewhere: the other windows' idle tabs, which
        // the click's "This window / All windows" question offers). Unlike the strip items, which _EnableMenuItems gates by
        // position, this gate needs session states, which only the page knows.
        //   enabled — true when at least one tab of this window or another one would park now.
        // Returns nothing. Throws the WinRT error of the property write; UI thread only (asserted).
        void SetAgentDeactivateIdleEnabled(bool enabled);
        // Agentmaster (deactivate — "Deactivate All Waiting-for-you", 2026-11-04): the same gate for the item that parks the
        // tabs whose session is WAITING FOR YOU (SessionState::WaitingForInput, the goldenrod dot), decided by the page at
        // flyout-open with the very lists that item's click acts on and offers (TerminalPage::_AnyStateTabToDeactivate
        // (WaitingForInput)). A tab that item parked stays Waiting-for-you but is dormant, and a dormant tab is never counted,
        // so the item grays itself once every such tab is parked — it can never be clicked into a no-op twice.
        // Kept apart from SetAgentDeactivateIdleEnabled so each item keeps a gate of its own: one state can have tabs to park
        // while the other has none.
        //   enabled — true when at least one tab of this window or another one would park now.
        // Returns nothing. Throws the WinRT error of the property write; UI thread only (asserted).
        void SetAgentDeactivateWaitingEnabled(bool enabled);
        void SetNewSessionModels(const std::vector<std::pair<std::wstring, std::wstring>>& models, bool isCodex, std::function<void(std::function<void(winrt::hstring)>)> specify = nullptr, std::function<void()> addPresets = nullptr); // Agentmaster (launch-model picker): swap the plain "New Session Here" item for a submenu — Default + one item per configured {displayName, modelId} — and (re)populate it; page-driven at flyout-open from ParseLaunchModels(AppSettings.launchModels). isCodex (or an empty list) keeps the PLAIN item (the models are Claude models — a codex spawn takes no --model) PRESETS: `addPresets` = the page's "Add presets…" opener, passed only while the user has no preset (ShouldOfferAddPresets); its presence is part of the rebuild key
        void SetForkSessionModels(const std::vector<std::pair<std::wstring, std::wstring>>& models, bool isManagedClaude, std::function<void(std::function<void(winrt::hstring)>)> specify = nullptr, std::function<void()> addPresets = nullptr); // Agentmaster (launch-model picker): same swap for "Fork session" — the submenu (Default + models) shows ONLY for a managed CLAUDE tab with a non-empty list (a fork is a launch, so --model applies); a Codex tab (codex fork takes no --model) and a plain shell tab (whose "Fork session" is really WT's duplicate-tab) keep the PLAIN item. Page-driven at flyout-open PRESETS: `addPresets` = the page's "Add presets…" opener, passed only while the user has no preset (ShouldOfferAddPresets); its presence is part of the rebuild key
        void SetFavoriteAndCloseAllVisible(bool visible); // Agentmaster (FAVORITES.md): show/hide the "★ Favorite & close all tabs" close-submenu item (shown only when the window hosts >=1 managed session; page-driven at flyout-open)
        void SetAgentFolderCloseVisible(bool visible); // Agentmaster: show/hide the "Close ▸ Of Same Folder" + "Other of Same Folder" close-submenu items (managed agent-session tabs only — they close every live session sharing THIS session's effective work dir; page-driven at flyout-open)
        void SetColorPickerEnabled(bool enabled); // Agentmaster (tab color modes — NoColor/"Remove colors"): gray/restore the "Change tab color..." context-menu item AND gate AttachColorPicker (the openTabColorPicker action), so NO tab — managed or shell — can be recolored while the mode is NoColor. TOGGLEABLE (not a one-shot disable) — seeded at tab registration, swept strip-wide on a mode change (_ReapplyManagedTabColors), re-asserted by the managed paint seam (_ApplySessionTabColor) + at flyout-open

        til::event<winrt::delegate<void()>> RequestFocusActiveControl;

        til::event<winrt::Windows::Foundation::EventHandler<winrt::Windows::Foundation::IInspectable>> Closed;
        til::event<winrt::Windows::Foundation::EventHandler<winrt::Windows::Foundation::IInspectable>> CloseRequested;
        til::property_changed_event PropertyChanged;

        til::typed_event<TerminalApp::TerminalPaneContent> RestartTerminalRequested;

        til::typed_event<TerminalApp::Tab, IInspectable> ActivePaneChanged;
        til::event<winrt::delegate<>> TabRaiseVisualBell;
        til::event<winrt::delegate<>> TabColorChanged; // Agentmaster: runtime tab color set/reset -> page syncs the per-directory color
        til::event<winrt::delegate<>> MoveTabToStartRequested; // Agentmaster: context-menu "Move to start" -> page relocates this tab to the first movable slot
        til::event<winrt::delegate<>> MoveTabToEndRequested; // Agentmaster: context-menu "Move to end" -> page relocates this tab to the last slot
        til::event<winrt::delegate<winrt::hstring /*modelId*/>> NewSessionHereRequested; // Agentmaster: context-menu "New Session Here" -> page spawns a managed agent session in this tab's working dir. modelId = the launch-model picker's per-LAUNCH `--model <id>` pick ("" = Default — the plain item and the submenu's Default both send it)
        til::event<winrt::delegate<winrt::hstring /*modelId*/>> ForkSessionRequested; // Agentmaster (launch-model picker): a "Fork session" SUBMENU pick -> page forks THIS tab's managed Claude session with that model (_ForkManagedSessionById; "" = Default). Raised ONLY by the submenu form (shown solely on managed Claude tabs); the plain item keeps the upstream duplicate-tab action dispatch, which reaches the same fork seam
        til::event<winrt::delegate<>> MarkUnreadRequested; // Agentmaster: context-menu "Mark Unread" -> page flashes this tab's red ring until visited (even if it's the focused tab)
        til::event<winrt::delegate<>> OpenInExplorerRequested; // Agentmaster: context-menu "Open In Explorer" -> page opens this tab's managed session's EFFECTIVE work dir (inferred → cwd) in explorer.exe via the shared OpenSessionFolder action (the overlay Open Path twin)
        til::event<winrt::delegate<>> TriageMoveRequested; // Agentmaster (Waiting-for-you + Error triage): context-menu "Move to Idle/Done" / "Move to Waiting-for-you" -> page moves this tab's managed session between WaitingForInput/Error and Idle/Done (direction re-derived from the live state; an Error demote is the error DISMISSAL); EXPLICITLY separate from "Mark Unread" (no sticky flag, no ring flash)
        til::event<winrt::delegate<>> FavoriteRequested; // Agentmaster (FAVORITES.md): context-menu "Favorite"/"Unfavorite" -> page toggles this tab's session star (SessionStore), the same toggle as the Sessions page's ★ column
        til::event<winrt::delegate<>> TagEditorRequested; // Agentmaster (bookmark tags): context-menu "Tags" -> page opens the tag panel for this tab's session (name a new tag + toggle the existing ones; an islands-safe Popup — a Flyout-hosted text box gets no keypresses)
        til::event<winrt::delegate<>> AutoRenameRequested; // Agentmaster (AI_TITLES.md §13): context-menu "Rename Automatically" -> page asks the AI titles for a new title of this tab's session (_RenameSessionAutomatically)
        til::event<winrt::delegate<>> NoteEditorRequested; // Agentmaster (SESSION_NOTES.md §3a): context-menu "Set Note… (F3)" / "Edit Note… (F3)" -> page opens the note editor card for this tab's session, under the tab (an islands-safe Popup, like the Tags panel — a ContentDialog's text box gets no keypresses)
        til::event<winrt::delegate<winrt::hstring /*tag*/, winrt::Windows::UI::Xaml::UIElement /*anchor*/>> TagBadgeHoverBegin; // Agentmaster (bookmark tags): the pointer entered a header bookmark badge -> page shows the rich tag hover panel (sessions carrying the tag + status, click == jump) anchored at the badge
        til::event<winrt::delegate<>> TagBadgeHoverEnd; // Agentmaster (bookmark tags): the pointer left a header bookmark badge -> page schedules the hover panel's grace-timer close (canceled if the pointer crosses into the panel)
        til::event<winrt::delegate<>> RenamerOpenChanged; // Agentmaster (tab title fit): the header's rename box just OPENED (ActivateTabRenamer, after BeginRename) or CLOSED (the header's RenameEnded) -> page re-applies this tab's width bounds (TerminalPage::_ApplyTabSizingToTab), which hold the SELECTED tab of an Equal-width strip at the maximum tab width while the box is open (RenamingTabWidth) and drop that hold when it closes, then keeps the tab in the strip's view while the box is open (TerminalPage::_TrackRenamingTabInStrip — the strip ignores bring-into-view requests, so focusing the box no longer scrolls it into view). Raised AFTER the box's visibility flipped, so a handler reading the header's InRename() sees the new state
        til::event<winrt::delegate<>> ActivateSessionRequested; // Agentmaster (eager-init): context-menu "Activate Tab" -> page starts this tab's DORMANT session's claude IN PLACE (TermControl::InitializeWithSize), no focus change
        // Agentmaster (deactivate): the SCOPE codes DeactivateTabsRequested carries — which tabs the page
        // parks (TerminalPage::_DeactivateTabsFromMenu). Codes 0–6 mirror the "Close ▸" submenu's scopes one
        // for one. The five strip scopes act on THIS window only; the two folder scopes reach EVERY window,
        // like their Close twins. The two STATE scopes (7 = Idle, 8 = Waiting-for-you) have no Close twin:
        // they pick tabs by their session's state, in this window or — answered so — in every window
        // (TerminalPage::_DeactivateStateTabsAsking). ⚠ The values are part of the menu <-> page contract: add
        // a new scope at the end and teach the page's dispatcher about it, never renumber (an unknown code is
        // refused and logged, so a mismatch parks nothing rather than the wrong tabs). The session menu mirrors
        // these codes (AgentManagerContent::SessionMenuScope, static_asserted where the page wires it), and its
        // one extra code (kSessionMenuScopeFavoriteAllTabs) takes the next free number after them.
        static constexpr int32_t kDeactivateScopeThisTab{ 0 }; // the right-clicked tab alone
        static constexpr int32_t kDeactivateScopeOtherTabs{ 1 }; // every other tab of this window; the right-clicked one keeps running
        static constexpr int32_t kDeactivateScopeAllTabs{ 2 }; // every tab of this window, the right-clicked one included
        static constexpr int32_t kDeactivateScopeTabsBefore{ 3 }; // every tab LEFT of the right-clicked one (a lower strip index); it keeps running
        static constexpr int32_t kDeactivateScopeTabsAfter{ 4 }; // every tab RIGHT of the right-clicked one (a higher strip index); it keeps running
        static constexpr int32_t kDeactivateScopeSameFolder{ 5 }; // every live session of the right-clicked session's effective work dir, in every window, itself included
        static constexpr int32_t kDeactivateScopeOtherSameFolder{ 6 }; // the same folder batch minus the right-clicked session, which keeps running
        static constexpr int32_t kDeactivateScopeIdleTabs{ 7 }; // "Deactivate All Idle Tabs": every tab of this window whose session is IDLE (the gray dot, SessionState::Idle) and can be parked now; a Running / Waiting-for-you / Needs-approval / Error / Done session keeps running, the right-clicked one included. The page asks "This window / All windows" first when other windows hold idle tabs too (TerminalPage::_DeactivateStateTabsAsking)
        static constexpr int32_t kDeactivateScopeWaitingTabs{ 8 }; // "Deactivate All Waiting-for-you" (2026-11-04): the idle scope's twin for the WAITING-FOR-YOU state (the goldenrod dot, SessionState::WaitingForInput: the turn is done and the session waits for the user's next message) — every tab of this window in that state that can be parked now; a Running / Needs-approval / Error / Idle / Done session keeps running, the right-clicked one included. A parked tab KEEPS the state (RestoredSessionState preserves it), so its dot, unread ring and Telegram topic stay; a prompt queued for it waits until the tab is woken. Asks "This window / All windows" like the idle scope (TerminalPage::_DeactivateStateTabsAsking). The session menu's own extra code, kSessionMenuScopeFavoriteAllTabs, moved from 8 to 9 for it
        til::event<winrt::delegate<int32_t /*scope*/>> DeactivateTabsRequested; // Agentmaster (deactivate): context-menu "Deactivate ▸ ..." -> page parks tabs back in the DORMANT waiting-for-focus state a freshly reopened window's tabs sit in (claude shut down, tab kept in place; focusing/activating it resumes the conversation). scope: one of the kDeactivateScope* codes above
        til::event<winrt::delegate<>> CloseTabsBeforeRequested; // Agentmaster: context-menu "Close > Close tabs to the left" -> page closes every tab left of this one
        til::event<winrt::delegate<>> CloseAllTabsRequested; // Agentmaster: context-menu "Close > Close all tabs" -> page closes every tab in this window (the window then stays on its Agent Manager page)
        til::event<winrt::delegate<>> FavoriteAndCloseAllTabsRequested; // Agentmaster (FAVORITES.md): context-menu "Close > ★ Favorite & close all tabs" -> page stars every managed session, then closes every tab
        til::event<winrt::delegate<>> CloseSessionsOfSameFolderRequested; // Agentmaster: context-menu "Close > Of Same Folder" -> page closes EVERY live managed session sharing THIS tab's session's effective work dir (incl. this one), cross-window, after one confirm listing the titles (_ConfirmAndCloseClaudeSessionsInFolder)
        til::event<winrt::delegate<>> CloseOtherSessionsOfSameFolderRequested; // Agentmaster: context-menu "Close > Other of Same Folder" -> the same folder batch MINUS this tab's session (it stays open)
        til::event<winrt::delegate<int32_t /*which*/>> CopySessionFieldRequested; // Agentmaster: context-menu "Copy > <field>" -> page copies that field of this tab's managed session via the shared CopySessionField action (the same options as the per-tab overlay's copy button); `which` is the copy-menu code (see AgentCopyActions.h)
        til::event<winrt::delegate<>> ShowTranscriptRequested; // Agentmaster (transcript overlay): context-menu "Show Transcript" (below "Copy >") or "Copy > Transcript > Show" -> page opens the transcript reading view over the window for this tab's managed session (TerminalPage::_ShowTranscriptOverlayForSession)
        til::event<winrt::delegate<winrt::hstring /*title*/, winrt::hstring /*body*/, winrt::TerminalApp::IPaneContent /*content*/>> TabToastNotificationRequested;
        til::typed_event<IInspectable, IInspectable> TaskbarProgressChanged;

        // The TabViewIndex is the index this Tab object resides in TerminalPage's _tabs vector.
        WINRT_PROPERTY(uint32_t, TabViewIndex, 0);
        // The TabViewNumTabs is the number of Tab objects in TerminalPage's _tabs vector.
        WINRT_PROPERTY(uint32_t, TabViewNumTabs, 0);

        WINRT_OBSERVABLE_PROPERTY(winrt::hstring, Title, PropertyChanged.raise);
        WINRT_OBSERVABLE_PROPERTY(winrt::hstring, Icon, PropertyChanged.raise);
        WINRT_OBSERVABLE_PROPERTY(bool, ReadOnly, PropertyChanged.raise, false);
        WINRT_PROPERTY(winrt::Microsoft::UI::Xaml::Controls::TabViewItem, TabViewItem, nullptr);

        WINRT_OBSERVABLE_PROPERTY(winrt::Windows::UI::Xaml::FrameworkElement, Content, PropertyChanged.raise, nullptr);

    private:
        // Agentmaster: widened from upstream's 165 — the rename box (now multi-line) was capping
        // at ~half a wide tab's width. This is a MaxWidth, so a narrow Equal-mode tab still clamps
        // the box to the tab; it only lets the box use more room when the tab is wide.
        static constexpr double HeaderRenameBoxWidthDefault{ 360 };
        static constexpr double HeaderRenameBoxWidthTitleLength{ std::numeric_limits<double>::infinity() };

        winrt::Windows::UI::Xaml::FocusState _focusState{ winrt::Windows::UI::Xaml::FocusState::Unfocused };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _duplicateTabMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _splitTabMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _moveToNewWindowMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _moveRightMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _moveLeftMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _moveToStartMenuItem{ nullptr }; // Agentmaster
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _moveToEndMenuItem{ nullptr }; // Agentmaster
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _exportTabMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _findMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _restartConnectionMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _newSessionHereMenuItem{ nullptr }; // Agentmaster: spawn a managed agent session in this tab's working dir (the PLAIN form — shown for a Codex tab / an empty model list; see _newSessionHereSubMenu)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _newSessionHereSubMenu{ nullptr }; // Agentmaster (launch-model picker): the SUBMENU form of "New Session Here" — Default + one item per configured model; the page repopulates it at flyout-open (SetNewSessionModels) and exactly one of the pair is visible
        std::wstring _newSessionModelsKey; // Agentmaster (launch-model picker): change-gate for the submenu rebuild — the joined {name,id} list last built, so an unchanged settings list skips the item churn at every flyout-open
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _forkSessionSubMenu{ nullptr }; // Agentmaster (launch-model picker): the SUBMENU form of "Fork session" — Default + one item per configured model, raising ForkSessionRequested; the page repopulates it at flyout-open (SetForkSessionModels) and exactly one of {_duplicateTabMenuItem, this} is visible
        std::wstring _forkModelsKey; // Agentmaster (launch-model picker): the fork submenu's rebuild change-gate (the _newSessionModelsKey idiom)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _markUnreadMenuItem{ nullptr }; // Agentmaster: "Mark Unread" — flash this tab's red ring until visited; kept as a member so the page can show/hide it per managed-session-tab (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _openInExplorerMenuItem{ nullptr }; // Agentmaster: "Open In Explorer" — open the session's working dir; kept as a member so the page can show/hide it per managed-session-tab (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _triageMoveMenuItem{ nullptr }; // Agentmaster (Waiting-for-you + Error triage): status-adaptive "Move to Idle/Done" / "Move to Waiting-for-you" — member so the page sets its visibility + label/icon per the session's state at flyout-open (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _favoriteMenuItem{ nullptr }; // Agentmaster (FAVORITES.md): "Favorite"/"Unfavorite" — toggle this tab's session star; member so the page sets visibility + label per managed-session-tab (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _tagMenuItem{ nullptr }; // Agentmaster (bookmark tags): "Tag" — open the tag panel for this tab's session; member so the page can show/hide it per managed-session-tab (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _autoRenameMenuItem{ nullptr }; // Agentmaster (AI_TITLES.md §13): "Rename Automatically" right under "Rename tab (F2)" — raises AutoRenameRequested; a member so the page can show, hide and gray it per tab (SetAgentAutoRenameState)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _noteMenuItem{ nullptr }; // Agentmaster (SESSION_NOTES.md §3a): "Set Note… (F3)" / "Edit Note… (F3)" right under "Rename tab (F2)" — raises NoteEditorRequested; a member so the page can show it (managed-session tabs only) and set its label at flyout-open (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _filterSubMenu{ nullptr }; // Agentmaster (SIDE_PANEL.md §2l "The tab menu's Filter"): "Filter ▸" right under "Tags" — the side panel card menu's Filter lines for this tab's session; built EMPTY and collapsed (no tooltip, no AutomationId: a tab whose menu never opens carries neither), filled + shown per managed-session tab at every flyout-open by the page (AgentFilterSubMenu → TerminalPage::_SidePanelFillTabFilterMenu)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _activateSessionMenuItem{ nullptr }; // Agentmaster (eager-init): "Activate Tab" — start this tab's DORMANT session in place; member so the page shows it only when the session's claude hasn't started (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeOtherTabsMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeTabsBeforeMenuItem{ nullptr }; // Agentmaster: "Close tabs to the left" (the left-hand twin of _closeTabsAfterMenuItem)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeTabsAfterMenuItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeAllTabsMenuItem{ nullptr }; // Agentmaster: "Close all tabs" — the whole-window twin of "Close other tabs"
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _favoriteAndCloseAllTabsMenuItem{ nullptr }; // Agentmaster (FAVORITES.md): "★ Favorite & close all tabs" — star every managed session, then close all; member so the page can show/hide it per whether the window hosts a managed session (collapsed by default)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeSessionsOfSameFolderMenuItem{ nullptr }; // Agentmaster: "Close ▸ Of Same Folder" — close every live managed session sharing this tab's session's folder; collapsed by default, shown only for a managed session tab (SetAgentFolderCloseVisible)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeOtherSessionsOfSameFolderMenuItem{ nullptr }; // Agentmaster: "Close ▸ Other of Same Folder" — the same folder batch minus this tab's session
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _deactivateSubMenu{ nullptr }; // Agentmaster (deactivate): the "Deactivate ▸" submenu directly ABOVE "Close ▸" — park session tabs dormant (claude shut down, tab kept; focus/activate resumes); collapsed by default, shown only for a managed, non-adopted session tab (SetAgentDeactivateState)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateTabMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Deactivate Tab" — this tab; grayed while its session is already dormant
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateTabsBeforeMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Tabs to the Left" — every managed session tab LEFT of this one in this window (the twin of "Close tabs to the left"); grayed on the left-most tab (_EnableMenuItems)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateTabsAfterMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Tabs to the Right" — every managed session tab RIGHT of this one in this window (the twin of "Close tabs to the right"); grayed on the right-most tab (_EnableMenuItems)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateOtherTabsMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Other Tabs" — every OTHER managed session tab in this window (this one keeps running); grayed when this is the window's only tab (_EnableMenuItems)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateSessionsOfSameFolderMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Of Same Folder" — every live managed session sharing this tab's session's effective work dir, this one included, in EVERY window (the twin of "Close ▸ Of Same Folder", without its confirm)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateOtherSessionsOfSameFolderMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Other of Same Folder" — the same folder batch minus this tab's session, which keeps running
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateAllTabsMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ All Tabs" — every managed session tab in this window ("as if the app had just opened")
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateIdleTabsMenuItem{ nullptr }; // Agentmaster (deactivate): "Deactivate ▸ Deactivate All Idle Tabs" — every tab of this window whose session is Idle (kDeactivateScopeIdleTabs), or of every window when the page's question is answered so; grayed while none would park in any window (SetAgentDeactivateIdleEnabled)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _deactivateWaitingTabsMenuItem{ nullptr }; // Agentmaster (deactivate, 2026-11-04): "Deactivate ▸ Deactivate All Waiting-for-you" — every tab of this window whose session is Waiting-for-you (kDeactivateScopeWaitingTabs), or of every window when the page's question is answered so; the submenu's last item; grayed while none would park in any window (SetAgentDeactivateWaitingEnabled)
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closePaneMenuItem{ nullptr };
        // Agentmaster: the "Move tab" / "Close" sub-menus and the "Close tab" item are members (not
        // locals in _CreateContextMenu). They were promoted so the old pinned Manager tab could gray
        // them out; the Manager is a page behind the tab strip's Home button now (never a tab), so
        // nothing grays them any more — they simply stay members.
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _moveSubMenu{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _closeSubMenu{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _closeTabMenuItem{ nullptr };
        // Agentmaster: the "Rename Tab" item, a member for the same historical reason (every tab is
        // renameable now — the fixed-title Manager tab that disabled it is gone).
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _renameTabMenuItem{ nullptr };
        // Agentmaster (tab color modes — NoColor/"Remove colors"): the "Change tab color..." item, kept
        // as a member so SetColorPickerEnabled can gray/restore it per the GLOBAL tab-color mode (a
        // TOGGLE, not a one-shot disable). _colorPickerDisabled also gates
        // AttachColorPicker() so the openTabColorPicker action / command-palette path is blocked too.
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _chooseColorMenuItem{ nullptr };
        bool _colorPickerDisabled{ false };
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): the tab's ContextFlyout, made EMPTY in _Setup; its lines are
        // added by EnsureContextMenu at the first open. Every menu member item above and below stays NULL until then.
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _contextMenuFlyout{ nullptr };
        // True once EnsureContextMenu built the lines. Every setter that is not part of the open path checks it: before
        // the build it only records its state (or does nothing, when _PrepareTabContextMenu re-applies it at every open).
        bool _contextMenuBuilt{ false };
        // Agentmaster: the "Copy >" submenu (session id / path / branch / current prompt / Claude & Codex
        // launch CLI / summary / transcript) mirroring the per-tab overlay's copy button. Kept as a member so the page
        // can show/hide it (SetAgentCopyMenuVisible) per whether this tab currently hosts a managed agent
        // session; built collapsed in _CreateContextMenu, its items raise CopySessionFieldRequested.
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _copySessionSubMenu{ nullptr };
        // Agentmaster: the two launch-CLI items inside _copySessionSubMenu, kept as members so
        // SetAgentCopyMenuVisible can reveal ONLY the one matching the session's agent (Claude vs Codex).
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _copyClaudeCliItem{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _copyCodexCliItem{ nullptr };
        // Agentmaster (PENDING_INPUT.md): "Copy Current Prompt" — the unsent-draft item, a member for the
        // same reason: SetAgentCopyMenuVisible shows it only for a CLAUDE session (Codex has no input box).
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _copyCurrentPromptItem{ nullptr };
        // Agentmaster (transcript overlay): "Show Transcript (F4)", directly below "Copy >". A member so
        // SetAgentCopyMenuVisible shows / hides it TOGETHER with the Copy submenu — it is session-only for
        // the same reason (a plain shell tab has no transcript). Raises ShowTranscriptRequested. The label
        // names F4, the agentShowSessionTranscript action's default key (TRANSCRIPT_OVERLAY.md §3m).
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutItem _showTranscriptMenuItem{ nullptr };
        uint32_t _reservedLeadingTabs{ 0 }; // Agentmaster: count of pinned, non-bulk-closable leading tabs — 0 today (the pinned Manager tab it counted is now a page behind the Home button); fed by UpdateTabViewIndex, read by _EnableMenuItems
        winrt::TerminalApp::ShortcutActionDispatch _dispatch;
        Microsoft::Terminal::Settings::Model::IActionMapView _actionMap{ nullptr };
        winrt::hstring _keyChord{};

        // Agentmaster (tab tooltip): the rich, session-aware tooltip pushed by TerminalPage (see
        // SetAgentToolTip). TerminalPage builds the whole body element (a dark, summary-style card); the
        // shared AgentSessionToolTipHost HOSTS it on ONE reused, framework-managed ToolTip attached to this
        // tab's TabViewItem (Content swapped only while CLOSED; detached + nulled on an owner recycle/unload/
        // shutdown and re-attached on the next Loaded; the lazy PointerEntered build hook + the wheel hook).
        // While the host is Active, _UpdateToolTip defers to it instead of the default title+keychord.
        // Created on first use (AgentToolTipHost); null until then — every forwarder treats null as "no card".
        // The host's handlers weak-capture the host, and nothing here is torn down in ~Tab: Shutdown (UI
        // thread) detaches it, because a page teardown can destroy tabs off the UI thread.
        std::shared_ptr<AgentSessionToolTipHost> _agentToolTipHost;

        winrt::Microsoft::Terminal::Settings::Model::ThemeColor _themeColor{ nullptr };
        winrt::Microsoft::Terminal::Settings::Model::ThemeColor _unfocusedThemeColor{ nullptr };
        til::color _tabRowColor;

        // Agentmaster: per-tab refresh gates (the N×M half of the 2026-08-14 RDP freeze).
        // _themeColorSeeded arms ThemeColor()'s input-equality skip after the first real apply;
        // _lastAppliedTabColorKey is the (color, deselected color, the two font picks the tab-row color
        // decides) render key that lets
        // _ApplyTabColorOnUIThread no-op an identical re-apply — skipping its ~20-brush resource-
        // dictionary rewrite and _RefreshVisualState's RequestedTheme Light→Dark→restore flip —
        // and _tabColorCleared lets _ClearTabBackgroundColor no-op once already cleared (the FIRST
        // clear still runs: GH#11382 wants the Transparent hit-test background even on a
        // never-colored tab).
        bool _themeColorSeeded{ false };
        bool _tabColorCleared{ false };
        std::optional<std::array<til::color, 3>> _lastAppliedTabColorKey;

        Microsoft::Terminal::Settings::Model::TabCloseButtonVisibility _closeButtonVisibility{ Microsoft::Terminal::Settings::Model::TabCloseButtonVisibility::Always };

        std::shared_ptr<Pane> _rootPane{ nullptr };
        std::shared_ptr<Pane> _activePane{ nullptr };
        std::shared_ptr<Pane> _zoomedPane{ nullptr };

        winrt::Microsoft::Terminal::Settings::Model::IconStyle _lastIconStyle;
        winrt::hstring _lastIconPath{};
        std::optional<winrt::Windows::UI::Color> _runtimeTabColor{};
        // Agentmaster (tab color modes — NoColor/"Remove colors"): the runtime color PARKED while
        // the mode is active — the visual is shed (_runtimeTabColor cleared) but the value is kept
        // here so persistence (GetPersistableTabColor / BuildStartupActions) still records it and
        // leaving the mode restores it (SetTabColorSuspended(false)). Never rendered.
        std::optional<winrt::Windows::UI::Color> _suspendedTabColor{};
        winrt::TerminalApp::TabHeaderControl _headerControl{};
        winrt::TerminalApp::TerminalTabStatus _tabStatus{};
        // Agentmaster (accessibility, E2E_TESTING.md §6.3): the state word the page last gave SetAgentAutomationSession
        // ("" = the tab shows no dot), the first facet of the TabViewItem's ItemStatus.
        std::wstring _agentAutomationStateWord;
        // Agentmaster (AI_TITLES.md §13): this tab's session is getting a new title from the AI now (SetAgentTitleWriting) — the
        // one facet of the ItemStatus that is no TabStatus property: the header pulses by a call, so nothing binds to it.
        bool _agentTitleWriting{ false };
        // Agentmaster (accessibility): the subscription to _tabStatus.PropertyChanged that recomposes the TabViewItem's
        // ItemStatus whenever a facet the header shows changes (the handler holds a WEAK ref to this tab: the status
        // object is this tab's own member, so a strong capture would be a cycle). Revoked with the tab.
        winrt::Windows::UI::Xaml::Data::INotifyPropertyChanged::PropertyChanged_revoker _agentAutomationStatusRevoker;
        // Agentmaster (accessibility): compose the TabViewItem's ItemStatus from _agentAutomationStateWord and the
        // TabStatus facets (not started, unread, unsent draft, favorite, cache warm, the page's selection pill, the tags)
        // and _agentTitleWriting ("being renamed"), and write it when it changed. A tab with no state word gets no status (a plain shell tab says nothing). Never
        // throws: a failure is logged (Rule #18) and the status stays as it was.
        void _UpdateAgentItemStatus() noexcept;

        winrt::TerminalApp::ColorPickupFlyout _tabColorPickup{ nullptr };
        winrt::event_token _colorSelectedToken;
        winrt::event_token _colorClearedToken;
        winrt::event_token _pickerClosedToken;

        struct ContentEventTokens
        {
            winrt::TerminalApp::IPaneContent::BellRequested_revoker BellRequested;
            winrt::TerminalApp::IPaneContent::TitleChanged_revoker TitleChanged;
            winrt::TerminalApp::IPaneContent::TabColorChanged_revoker TabColorChanged;
            winrt::TerminalApp::IPaneContent::TaskbarProgressChanged_revoker TaskbarProgressChanged;
            winrt::TerminalApp::IPaneContent::ConnectionStateChanged_revoker ConnectionStateChanged;
            winrt::TerminalApp::IPaneContent::ReadOnlyChanged_revoker ReadOnlyChanged;
            winrt::TerminalApp::IPaneContent::FocusRequested_revoker FocusRequested;
            winrt::TerminalApp::IPaneContent::NotificationRequested_revoker NotificationRequested;

            // These events literally only apply if the content is a TermControl.
            winrt::Microsoft::Terminal::Control::TermControl::KeySent_revoker KeySent;
            winrt::Microsoft::Terminal::Control::TermControl::CharSent_revoker CharSent;
            winrt::Microsoft::Terminal::Control::TermControl::StringSent_revoker StringSent;

            winrt::TerminalApp::TerminalPaneContent::RestartTerminalRequested_revoker RestartTerminalRequested;
        };
        std::unordered_map<uint32_t, ContentEventTokens> _contentEvents;

        winrt::event_token _rootClosedToken{};

        std::vector<uint32_t> _mruPanes;
        uint32_t _nextPaneId{ 0 };

        bool _receivedKeyDown{ false };
        bool _iconHidden{ false };
        bool _changingActivePane{ false };

        winrt::hstring _runtimeTabText{};
        bool _inRename{ false };
        winrt::Windows::UI::Xaml::Controls::TextBox::LayoutUpdated_revoker _tabRenameBoxLayoutUpdatedRevoker;

        void _Setup();

        SafeDispatcherTimer _bellIndicatorTimer;
        void _BellIndicatorTimerTick(const Windows::Foundation::IInspectable& sender, const Windows::Foundation::IInspectable& e);

        void _UpdateHeaderControlMaxWidth();

        void _CreateContextMenu();
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): makes the EMPTY flyout (_contextMenuFlyout) the tab item's
        // ContextFlyout, with its Opening (EnsureContextMenu) and its Closed (GH#5750's focus hand-back, TCM-K2's
        // popup guard). Runs once, from _Setup, after _MakeTabViewItem. Throws what XAML throws (a fresh tab only).
        void _CreateContextMenuShell();
        // Agentmaster (PRESSURE_POINTS.md item 4, stage 3): creates every member menu item and submenu (they are NULL
        // until the menu is built), so _CreateContextMenu and its helpers can fill them exactly as before. Called at
        // the start of every build attempt: a retry after a failed build gets fresh objects. Throws what XAML throws.
        void _AllocateContextMenuMembers();
        winrt::hstring _CreateToolTipTitle();

        void _DetachEventHandlersFromContent(const uint32_t paneId);
        void _AttachEventHandlersToContent(const uint32_t paneId, const winrt::TerminalApp::IPaneContent& content);
        void _AttachEventHandlersToPane(std::shared_ptr<Pane> pane);

        void _UpdateActivePane(std::shared_ptr<Pane> pane);
        void _UpdateMenuItemStates();

        winrt::hstring _GetActiveTitle() const;

        void _RecalculateAndApplyReadOnly();

        void _UpdateProgressState();

        void _UpdateConnectionClosedState();
        void _RestartActivePaneConnection();

        winrt::Windows::UI::Xaml::Media::Brush _BackgroundBrush();

        void _MakeTabViewItem();

        void _AppendMoveMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout);
        void _AppendDeactivateMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout); // Agentmaster (deactivate): the "Deactivate ▸" submenu, appended directly ABOVE "Close ▸"
        winrt::Windows::UI::Xaml::Controls::MenuFlyoutSubItem _AppendCloseMenuItems(winrt::Windows::UI::Xaml::Controls::MenuFlyout flyout);
        void _EnableMenuItems();
        void _UpdateSwitchToTabKeyChord();
        void _UpdateToolTip(); // Agentmaster note: while the rich session tooltip host is Active this defers to it (AgentSessionToolTipHost::Update — the moved _UpdateAgentToolTip); otherwise the default title + key-chord tooltip

        void _RecalculateAndApplyTabColor();
        void _ApplyTabColorOnUIThread(const winrt::Windows::UI::Color& color);
        void _ClearTabBackgroundColor();
        void _RefreshVisualState();

        bool _focused() const noexcept;
        void _updateIsClosable();

        void _addBroadcastHandlers(const winrt::Microsoft::Terminal::Control::TermControl& control, ContentEventTokens& events);

        void _chooseColorClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _renameTabClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _duplicateTabClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _splitTabClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _closePaneClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _exportTextClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);
        void _findClicked(const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::RoutedEventArgs& e);

        void _bubbleRestartTerminalRequested(TerminalApp::TerminalPaneContent sender, const winrt::Windows::Foundation::IInspectable& args);

        friend class ::TerminalAppLocalTests::TabTests;
    };
}
