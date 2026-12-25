// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the LAUNCH BAR: the agent toggle, the working-directory box (its validation underline and its
// path-picker drop-down) and the Launch / Fork buttons. ONE implementation for every surface that starts a session
// from a typed folder or a typed session id.
//
// WHAT: the row that reads "launch a [● Claude] session in [ box ] [Launch Claude] [Fork]" on the Agent Manager page.
// Its whole behavior lived inside AgentManagerContent (AgentManagerContent.Launch.cpp, plus the toolbar and drop-down
// builds in _BuildLayout). It is moved here VERBATIM so a second host, the side panel's "+" launcher card
// (TerminalPage.AgentSidePanel.cpp, SIDE_PANEL.md §2e), runs the exact same code: the same box validation (green =
// a session id found on disk, amber = a folder Launch will create, red = Launch disabled), the same drop-down
// (Browse…, RECENT / RECENT MATCHES, GIT WORKTREES, MATCHES / SUBFOLDERS), the same keys (Esc closes the drop-down,
// Enter commits without launching), the same Launch hover menu (models, Specify…, presets), the same launch, resume,
// fork and "Create & Launch" paths.
//
// THE TWO HOSTS (AgentLaunchBarHost):
//   - the Agent Manager page: the kind chip (Claude / Codex / the shells; the Claude <-> Codex toggle before 2026-11-14),
//     the drop-down parented into the page's own root, its "Claude not detected" modal, its staged toolbar reflow on every
//     width change (layoutChanged), Launch's model / preset hover menu, and the recent folders loaded once per window
//     (AgentManagerContent::LaunchRecentDirs hands the SAME list to the side panel);
//   - the LAUNCHER CARD — the side panel's "+" card, which the tab strip's "+" opens too (TAB_STRIP.md "The + button: the
//     launcher"): the same kind chip (it was a fixed "● Claude" chip, Codex "planned"), no hover menu (the card's own
//     MODEL / PRESET pills call SetLaunchTarget), the drop-down parented into the page Root() and hung under the whole
//     card (pickerAnchorBelow), the page's own "Claude not detected" dialog, and the extra hooks the Manager does not need:
//     launched (the card closes after a launch), textEdited (the card's box mirrors the Manager's box), kindChanged (the
//     card remembers the pick) and the dialog anchor (the card, so a "Couldn't create folder" dialog is dark).
//   - the side panel's FOLDER FILTER card (SIDE_PANEL.md §2l, the user's "By Folder -> <the picker of +>"): the same bar in
//     FOLDER-PICK MODE (AgentLaunchBarHost::pickFolder) — a "Folder" chip, the same box and drop-down with one more section
//     (the folders the panel's sessions work in), and a "Filter" button that hands the folder to the host instead of
//     launching anything. Every launch-only path (the hover menu, resume, fork, "Create & Launch", Browse…'s recent push)
//     stands aside in that mode (_PickMode()); with pickFolder empty the bar is the launch bar, byte for byte in behavior.
//
// THE KIND CHIP (the user's picks of 2026-11-14: "Chip opens a menu", "on all menus of this kind"): a host that sets
// AgentLaunchBarHost::kindMenu gets, in the agent element's place, a chip whose CLICK opens a menu — Claude, Codex, then
// every Windows Terminal profile of the new-tab menu (PowerShell, Command Prompt, WSL, the SSH folder, ...). The pick
// retargets the same box and Launch button: a shell is directory-only like Codex and its Launch reads "Open <profile>"
// (LaunchButtonLabel, AgentMaster/LauncherRules.h); Launch then calls host.spawnShell with the profile's GUID. The Agent
// Manager's row and the launcher card (the tab strip's + and the side panel's +, TAB_STRIP.md "The + button: the
// launcher") both set it; the old Claude <-> Codex toggle (codexToggle without kindMenu) and the fixed chip stay for any
// host that asks for them.
// THE LAUNCH TARGET: the launcher card picks a model or a preset on its own MODEL / PRESET pills instead of Launch's hover
// menu (host.hoverModelMenu false); it hands the pick to SetLaunchTarget, and a click on Launch starts the new Claude session
// with it. A host that never sets one launches Default, as before.
//
// THE RULES THIS CLASS KEEPS (each one has a comment at its code):
//   - The drop-down opens on a USER focus (Pointer / Keyboard), a tap, a keystroke, or when the HOST asks for it
//     (OpenPathPicker: the side panel's card opens with its list showing, 2026-10-19) — never on a programmatic
//     focus — and an Esc / Enter / blur dismissal sticks until the box is refocused or tapped (or the host opens it
//     again). "User focus" is read from the box's GettingFocus (the input mode as it was), never from GotFocus's
//     FocusState: XAML reports a programmatic focus there as Pointer or Keyboard (the last input device). A
//     programmatic text write (SetBoxText, a Browse… pick) never opens it either, because TextChanged arrives later,
//     when the box may hold focus.
//   - An open drop-down re-anchors under the box after the layout pass that follows its open, and after a host moves
//     the box (ReanchorPathPickerAfterLayout): XAML moves a popup's child to new offsets only in the next layout pass,
//     so a read before it anchors the list to the box's previous place.
//   - The drop-down rows never take focus (IsTabStop false, AllowFocusOnInteraction false): a row that took focus
//     would let the box's LostFocus tear the drop-down down before the click lands.
//   - ONE click on Launch launches, even while its hover menu is up (2026-10-19, the user's report: Launch needed a
//     double-click). The hover menu is a light-dismiss flyout, and XAML EATS the press that dismisses it: the press
//     only closes the menu and never reaches the button, and the next pointer move reopened the menu, so only a
//     double-click (no move between its presses) got through. The bar completes such a click itself: a press that
//     closes the menu arms it (_NoteLaunchMenuClosing), and the release on Launch that follows runs ClickLaunch when
//     the press was on Launch too (_OnLaunchButtonReleased). A second ClickLaunch within the double-click time is
//     ignored, so a double-click out of habit still launches once.
//     In EVERY host (SP-K1, 2026-10-23): in the side panel's "+" card a click still took two (measured on 0.8.0 by the
//     e2e suite) while the Agent Manager page's row took one. The arm now also knows a press from the pointer message
//     being processed (GetPointerInfo — a busy UI thread may process the press after the physical release, when the
//     button already reads up), and a RELEASE WATCH (_OnLaunchReleaseWatchTick) completes an armed press whose release
//     never reached Launch: it polls the physical button and, once it is up, judges the press and release points with
//     the last pointer position seen on Launch (_NoteLaunchPointerOnButton). Every arm, completion and decline is one
//     [launchbar] line in hooks.log, so a click that still does not launch says why.
//   - A programmatic Text write re-validates EXPLICITLY: TextChanged does not fire reliably while the box is off the
//     live tree (a hidden Manager page, a closed card), so the underline would stay on the previous text's state.
//   - The drop-down's geometry is never computed inside a layout pass: a resize goes through QueuePathPickerRelayout
//     (one coalesced dispatcher tick), because mutating a parented Popup mid-pass is the E_LAYOUTCYCLE fail-fast.
//   - Every caught exception is logged (Rule #18) with the context of the step that failed.
//
// OWNERSHIP: a host keeps the bar in a std::shared_ptr for its own lifetime (the Manager content, the page). The
// bar owns its XAML elements; every handler it wires on them captures a weak_ptr to the bar, so an element that
// outlives the bar (the host still holds it in its tree) runs handlers that do nothing. The host callbacks the
// bar calls capture the host WEAKLY (a winrt weak_ref), so a bar never keeps its host alive. The destructor only
// runs the noexcept, guarded Shutdown (a page teardown can run on a pool thread — the ~TerminalPage cascade rule).
//
// WinRT XAML types, so this lives in TerminalApp, not the plain-C++ AgentMaster/ engine directory. Include from TUs
// that include pch.h first (the projections come from the pch, like AgentSessionToolTip.h).

#pragma once

#include <cstdint> // uint32_t — the recent-folders limit getter
#include <functional> // the host callbacks
#include <memory> // std::shared_ptr / enable_shared_from_this — stable identity for weak-capturing handlers
#include <optional> // the pending programmatic text write (_programmaticTextPending)
#include <string> // paths, ids, titles
#include <vector> // the recent-folders list

#include "AgentMaster/LauncherRules.h" // LaunchKind / LaunchShellChoice / LaunchKindPick — the kind chip's model (pure, std-only)

namespace Agentmaster
{
    class SessionRegistry; // the shared fleet (session id -> working dir + title); complete in the .cpp
}

namespace winrt::TerminalApp::implementation
{
    // Agentmaster (SIDE_PANEL.md §2l — the side panel's By Folder filter): ONE row of the folder-picking bar's own drop-down
    // section, above RECENT — a folder the host's sessions work in, with how many do. Plain values: the host computes the
    // list (AgentLaunchBarHost::folderChoices) every time the drop-down is re-listed, so it follows the fleet.
    struct AgentLaunchFolderChoice
    {
        std::wstring dir; // the folder, in its display spelling (a row click drills the box into it, like a RECENT row)
        uint32_t sessions{ 0 }; // how many of the host's sessions work there (shown as "N sessions"; 0 shows no count)
        uint32_t colorArgb{ 0 }; // the dot before the path, 0xAARRGGBB — the folder's tab color; 0 = no dot (Remove colors)
    };

    // The recent-folders list (recent-dirs.json) of ONE window, newest first. Shared by every launch bar of the
    // window through a std::shared_ptr, so a folder launched from the side panel's card is at the top of the Agent
    // Manager's drop-down at once, and the other way round: one list, so the two bars can never save over each
    // other's additions. Loaded by the Agent Manager content at construction (LoadRecentDirs) and written back WHOLE
    // after every push (SaveRecentDirs). ⚠ Other WINDOWS keep their own copy, exactly as before this was shared:
    // the last window to push writes the file.
    struct AgentLaunchRecentDirs
    {
        std::vector<std::wstring> dirs; // newest first; capped at AppSettings::recentDirsLimit on every push
    };

    // Everything a launch bar needs from the surface that hosts it. The callbacks run on the UI thread, from a click,
    // a key-up or a hover-menu pick; each may be empty, which makes its action a no-op (the bar never throws for a
    // missing callback). Every callback must capture its host weakly (see OWNERSHIP in the file header).
    struct AgentLaunchBarHost
    {
        // True: the agent element is the Claude <-> Codex toggle BUTTON. False: a fixed "● Claude" chip, not clickable (the
        // folder-pick card's "Folder" chip). With false the bar never enters Codex mode, so spawnCodex is never called.
        // kindMenu (below) WINS over both: the Agent Manager's row and the launcher card set it (and leave this as it was),
        // so the toggle and the fixed Claude chip serve only a host that asks for neither.
        bool codexToggle{ true };
        // The window's shared recent-folders list. Null is allowed: the bar then makes its own empty list (nothing is
        // offered as RECENT until the first launch, and each push still saves the file).
        std::shared_ptr<AgentLaunchRecentDirs> recentDirs;
        // The panel the drop-down Popup is appended to, top/left aligned in grid row 0. Its coordinate space is the one
        // the drop-down's offsets are computed in, and its width is the "window" of the drop-down's width rule (out to
        // 90% of it). The Agent Manager passes its page root; the side panel passes the page Root().
        winrt::Windows::UI::Xaml::Controls::Grid popupHost{ nullptr };
        // How many grid rows the drop-down Popup spans in popupHost: 1 for the Agent Manager (its row 0 is the
        // toolbar), 3 for the page Root() (the whole grid, the tag editor's recipe). Any positive value works: the
        // Popup's offsets are measured from the top-left of its slot, which is popupHost's top-left either way.
        int32_t popupRowSpan{ 1 };
        // The element whose XamlRoot and ActualTheme the "Couldn't create folder" dialog takes. Must be in a forced-Dark
        // subtree so the dialog is dark: the Agent Manager's root, or the side panel's card.
        winrt::Windows::UI::Xaml::FrameworkElement dialogAnchor{ nullptr };
        // The UI thread's dispatcher (the Browse dialog's defer, the box's LostFocus check, the drop-down re-fit).
        winrt::Windows::System::DispatcherQueue dispatcher{ nullptr };
        // The shared session registry, read at call time (the Agent Manager receives its registry after the bar is
        // built). Null answers: a session id resolves through its transcript only, and RECENT lists no live folders.
        std::function<std::shared_ptr<::Agentmaster::SessionRegistry>()> registry;
        // AppSettings::recentDirsLimit, read at call time (0 / unset => 10, the shipped default).
        std::function<uint32_t()> recentDirsLimit;
        // AppSettings::launchModels ("Display name | model-id" lines), read when the Launch hover menu opens.
        std::function<std::wstring()> launchModels;
        // Start a NEW Claude session in `dir`. `target`: "" = Default (a plain click), else a model id or "@<presetId>"
        // from the Launch hover menu. The folder already exists (a "Create & Launch" created it) and is in the recent
        // list when this runs.
        std::function<void(const std::wstring& dir, const std::wstring& target)> spawnClaude;
        // Resume the FOUND session `id` (its transcript exists) in `dir`, titled `title` ("" = derive one).
        std::function<void(const std::wstring& id, const std::wstring& dir, const std::wstring& title)> resumeSession;
        // Fork the FOUND session `id` into a new conversation in `dir`, titled from `title`.
        std::function<void(const std::wstring& id, const std::wstring& dir, const std::wstring& title)> forkSession;
        // Start a NEW managed Codex session in `dir` (codexToggle hosts only).
        std::function<void(const std::wstring& dir)> spawnCodex;
        // No native claude.exe was found: show the host's "Claude not detected" notice. Nothing launches.
        std::function<void()> claudeMissing;
        // The "Specify…" opener the Launch hover menu hands to AgentFillModelPickItems (AgentModelMenu.h). Empty =
        // the menu has no "Specify…" item.
        std::function<void(std::function<void(winrt::hstring)>)> specifyModel;
        // PRESETS: show the host's "Add presets" dialog (where presets are added). The bar hands it to the hover menu
        // only while the user has no preset at all — it asks ::Agentmaster::ShouldOfferAddPresets() each time the menu
        // opens — so the "Add presets…" item takes the presets' place exactly then. Empty = never such an item.
        std::function<void()> addPresets;
        // The bar's own width just changed (the agent toggle's label, the Launch label, Fork shown or hidden). The
        // Agent Manager re-runs its staged toolbar reflow here; the side panel does not need it (its card re-places
        // itself on its own SizeChanged).
        std::function<void()> layoutChanged;
        // A launch, resume or fork was handed to its callback above, and the bar finished its own follow-up (a
        // resumed / forked id is cleared from the box). The side panel closes its card and re-syncs the box text.
        std::function<void()> launched;
        // The box text changed (typing, a drop-down pick, Browse, a programmatic set). The side panel mirrors it into
        // the Agent Manager's box, so the two boxes show the same text.
        std::function<void(const std::wstring& text)> textEdited;

        // --- FOLDER-PICK MODE (SIDE_PANEL.md §2l — the side panel's filter card: "By Folder -> <the picker of +>") ---
        // Set: the bar PICKS A FOLDER instead of launching — the same box, underline and drop-down (Browse…, RECENT, GIT
        // WORKTREES, MATCHES / SUBFOLDERS, plus the folderChoices section below), but the Launch button reads `pickLabel`,
        // has no hover menu (no models, no presets), never resumes or forks (a session id is no folder: red), never creates
        // a folder, and its click (or the host's key-up Enter, through ClickLaunch) calls this with the box's folder,
        // normalized. The agent element is a fixed "Folder" chip (codexToggle must be false), the box starts EMPTY (no
        // %USERPROFILE% seed), and a Browse… pick is NOT pushed into the recent folders (filtering is no launch; RECENT
        // stays the folders you launched in). Empty (the default): the launch bar, every path exactly as before.
        //   dir - the picked folder: an absolute path (the button is disabled for anything else), NormPath'd. A folder that
        //         is not on disk any more is allowed (a session may still have worked there): the underline turns amber.
        std::function<void(const std::wstring& dir)> pickFolder;
        // Pick mode only: the Launch button's words ("Filter"), and its tooltip. Empty = "Pick" / a generic tip.
        std::wstring pickLabel;
        std::wstring pickTip;
        // Pick mode only: the drop-down's own section, right under Browse… — the folders the host's sessions work in, most
        // used first (the side panel: the sessions in its scope that pass its other filters). Called at every re-list (an
        // open, each keystroke); the rows the box's text does not match are left out (a bare word: the path contains it,
        // case-insensitively; a rooted path: the folder lies under what is typed). Empty callback or an empty list: no
        // section. Never called outside pick mode.
        std::function<std::vector<AgentLaunchFolderChoice>()> folderChoices;
        // Pick mode only: that section's header ("FOLDERS OF THIS WINDOW'S SESSIONS"). Empty = "SESSION FOLDERS".
        std::wstring folderChoicesLabel;

        // --- THE KIND CHIP (the user's picks of 2026-11-14; see the file header) ---
        // True: the agent element is the KIND CHIP — a Button reading "● Claude ⌄" / "● Codex ⌄" / "<profile icon> PowerShell ⌄"
        // whose click opens a menu of Claude, Codex (when spawnCodex is set) and the shells (when spawnShell is set). It wins
        // over codexToggle. Never with pickFolder (the folder card keeps its fixed "Folder" chip). A pick changes the kind of
        // the very box and Launch button beside it and calls kindChanged.
        bool kindMenu{ false };
        // The shells the chip's menu lists, built by the host from Windows Terminal's new-tab menu at every menu open (and
        // when a remembered pick is applied, ApplyLaunchKindPick), so a profile added in Windows Terminal shows at once.
        // Empty callback or an empty tree: the menu lists no shells. Must not throw (a throw is logged; no shells then).
        std::function<std::vector<::Agentmaster::LaunchShellChoice>()> shellChoices;
        // Makes the icon element of a profile or folder from its resolved icon source (LaunchShellChoice::icon) — Windows
        // Terminal's own icon converter (TerminalPage::_CreateNewTabFlyoutIcon), so the menu and the chip wear the icons the
        // new-tab menu wore. Called for EVERY element (an element has one parent). Empty callback, an empty source or a null
        // result: no icon. Must not throw (a throw is logged; no icon then).
        std::function<winrt::Windows::UI::Xaml::Controls::IconElement(const std::wstring& icon)> makeIcon;
        // Open the shell profile `profileGuid` (named `profileName`, for the host's log) as a new tab starting in `dir` ("" =
        // the profile's own starting directory). The folder already exists (a "Create & Open" created it) and is in the
        // recent list when this runs. Empty = no shells in the chip's menu.
        std::function<void(const std::wstring& dir, const std::wstring& profileGuid, const std::wstring& profileName)> spawnShell;
        // The USER picked a kind on the chip's menu (never called for a programmatic ApplyLaunchKindPick). The launcher card
        // remembers the pick (AppSettings::launcherKind) and shows or hides its MODEL / PRESET rows; the Agent Manager needs
        // nothing (its row re-fits through layoutChanged, as for any label change).
        std::function<void()> kindChanged;
        // True (the default): hovering Launch opens the model / preset menu (PRESETS, HARNESSES.md §8.2). The launcher card
        // sets false: it shows the models and presets as pills of its own, and a hover menu over them would only repeat them.
        bool hoverModelMenu{ true };
        // Where the drop-down goes: null (the default) = right under the box, as on the Agent Manager page; set = right under THIS
        // element, on its left edge and as wide as it is (2026-12-25, the user: "have browse be vertically-left aligned as its not
        // now its goes to the right of the upper part" — the list started at the box, right of the kind chip). The launcher card
        // passes itself: its rows and its footer sit below the box, and the folder list — open with the card, the user's rule of
        // 2026-10-19 — must not cover them. The height cap measures the room below from there too.
        winrt::Windows::UI::Xaml::FrameworkElement pickerAnchorBelow{ nullptr };
        // Asked one tick after the box lost the keyboard: true = the keyboard is still INSIDE the host's card (in one of its other
        // boxes), so the drop-down stays open; it hangs under the card and covers none of them. The box's text is normalized all
        // the same. Empty (the default) or false = the drop-down closes, as on the Agent Manager page. Must not throw (a throw is
        // logged and reads as false).
        std::function<bool()> keepPickerOpen;
    };

    // ONE launch bar: build it with Create, put its parts into the host's layout (AgentElement, CwdColumn, LaunchButton,
    // ForkButton — in that order on the Agent Manager page), and call Shutdown on the UI thread when the host goes away.
    // UI thread only: every member reads or writes XAML objects of the host's thread.
    class AgentLaunchBar final : public std::enable_shared_from_this<AgentLaunchBar>
    {
    public:
        // Build a bar and all its XAML: the agent element, the box (seeded with %USERPROFILE%) with its underline, the
        // Launch and Fork buttons, the Launch hover-menu timer, and the drop-down Popup (appended to host.popupHost now).
        //   host    — what the bar calls and where it parents its drop-down (moved in).
        //   returns — the new bar (never null).
        //   throws  — std::bad_alloc on allocation failure, or winrt::hresult_error when XAML refuses an element (the
        //             host's build is on the UI thread; the Agent Manager's constructor and the side panel's first "+"
        //             click both let it propagate to their own containment).
        static std::shared_ptr<AgentLaunchBar> Create(AgentLaunchBarHost host);

        // Runs Shutdown (noexcept). Releases the XAML references; nothing here can throw.
        ~AgentLaunchBar();

        AgentLaunchBar(const AgentLaunchBar&) = delete; // one bar per set of controls: a copy would share them
        AgentLaunchBar& operator=(const AgentLaunchBar&) = delete;

        // The agent element to place before the box: the toggle Button (codexToggle) or the fixed chip Border.
        // Never null after Create.
        winrt::Windows::UI::Xaml::FrameworkElement AgentElement() const noexcept;
        // The Claude <-> Codex toggle button, or null on a codexToggle=false bar (the Agent Manager's staged reflow
        // measures it as part of the row).
        winrt::Windows::UI::Xaml::Controls::Button AgentToggleButton() const noexcept { return _launchAgentBtn; }
        // The working-directory box itself — the Agent Manager keeps it as _cwdBox (its reflow sizes it, the selection
        // pre-aims it). Write its Text through SetBoxText, or re-validate after a direct write (see the rules above).
        winrt::Windows::UI::Xaml::Controls::TextBox CwdBox() const noexcept { return _cwdBox; }
        // The box + its 2-px validation underline, stacked: THE element to place in the host's row.
        winrt::Windows::UI::Xaml::Controls::StackPanel CwdColumn() const noexcept { return _cwdCol; }
        // "Launch Claude" / "Create & Launch Claude" / "Resume session" (and the Codex twins); disabled on a red box.
        winrt::Windows::UI::Xaml::Controls::Button LaunchButton() const noexcept { return _launchBtn; }
        // "Fork" — visible only while the box holds a FOUND session id.
        winrt::Windows::UI::Xaml::Controls::Button ForkButton() const noexcept { return _forkBtn; }
        // The drop-down's panel (the Popup's child): a host that closes on an outside press treats a press under it as
        // inside (the side panel's card).
        winrt::Windows::UI::Xaml::Controls::Border PathPanel() const noexcept { return _pathPanelBorder; }

        // Paint the box's underline and set the Launch / Fork buttons for the box's current text (the rules in
        // _ValidateLaunchBox). Call after any programmatic Text write. Throws what a XAML property write throws on
        // the UI thread (never in practice; the hosts' callers are contained).
        void ValidateLaunchBox();

        // --- THE KIND CHIP and THE LAUNCH TARGET (see the file header) ---
        // What a click on Launch starts now (Claude, Codex or a shell). Never throws.
        ::Agentmaster::LaunchKind LaunchKind() const noexcept { return _launchKind; }
        // The current kind as a pick (the shell's GUID for a shell): what the launcher card persists after a user's pick
        // (FormatLaunchKindToken). Throws std::bad_alloc only.
        ::Agentmaster::LaunchKindPick LaunchKindPick() const;
        // Apply a pick made elsewhere — the launcher card's remembered one at its open — WITHOUT calling host.kindChanged: the
        // pick is checked against what the host offers now (ResolveLaunchKindPick: a gone profile, Codex or a shell on a host
        // that cannot start them, all fall back to Claude), then the chip and the Launch button are repainted and the box is
        // re-validated (a shell or Codex take folders only). A no-op on a bar without the kind chip. Never throws: a failure
        // is logged (Rule #18) and the bar keeps its previous kind.
        //   pick - the wanted kind (and profile).
        void ApplyLaunchKindPick(const ::Agentmaster::LaunchKindPick& pick) noexcept;
        // The Claude TARGET a plain Launch click starts a new session with: "" = Default (the Settings model), a model id, or
        // "@<presetId>" — the launcher card's MODEL / PRESET pills write it. Ignored for Codex, a shell, and a session id in
        // the box (a resume keeps its own snapshot). The hover menu's pick still launches with ITS target. Never throws
        // (std::wstring assignment aside: std::bad_alloc).
        //   target - the target ("" = Default).
        void SetLaunchTarget(const std::wstring& target);
        // The target set above ("" = Default). Never throws.
        const std::wstring& LaunchTarget() const noexcept { return _launchTarget; }
        // A first message is typed on the host's card (or no longer): Launch reads "Launch & send" for a new Claude session
        // (LaunchButtonLabel). The words only — the message itself is the host's, which sends it from its spawnClaude. Repaints on a
        // change only. Throws as ValidateLaunchBox.
        //   sends - a message is typed.
        void SetLaunchSends(bool sends);
        // True when the box's trimmed text is a session id (Launch then reads "Resume session"): the launcher card hides its
        // MODEL / PRESET rows (LauncherShowsModelRows). Never throws (a failed read answers false).
        bool BoxHoldsSessionId() const noexcept;
        // Repaint the agent element (● Claude / ● Codex). Throws as ValidateLaunchBox.
        void UpdateLaunchAgentButton();
        // Exactly what a click on Launch does: stop the hover-menu timer and close an open hover menu (a click is a
        // decision), then launch with the Default target. The Launch button's Click, the click the bar completes after
        // its hover menu ate the press (_OnLaunchButtonReleased), and the side panel's key-up Enter on a focused Launch
        // button call it. It also drops a pending eaten press (this IS the click), and it ignores a call that comes within
        // the system double-click time of the previous one (logged), so a double-click on Launch starts ONE session —
        // two clicks that fast are a habit from when the first click was eaten, never two launches.
        // Throws what the host callbacks throw (a click's own exposure); the menu close itself never throws.
        void ClickLaunch();
        // Exactly what a click on Fork does. Throws what the host callbacks throw.
        void ClickFork();
        // Close the drop-down (no dismissal latch: the next keystroke reopens it). Never throws in practice.
        void ClosePathPicker();
        // Open the drop-down NOW, on the host's request — exactly what a click in the box does: the dismissal latch
        // cleared, the list anchored under the box and sized against the window, re-listed for the box's text, opened,
        // and re-anchored once more after the next layout pass. The side panel's "+" card calls it so the card opens
        // with its folder list showing (the user's rule, 2026-10-19; the list stayed closed until a click or a key
        // before). An open list is re-fitted and re-listed; a no-op after Shutdown. The rows read the disk (subfolders,
        // git branches), as at every open.
        // ⚠ Call it only once the box is laid out where it will be seen: the anchor reads the box's LAST layout, and a
        // box inside a popup that was just opened or moved is still at its previous place — (0,0) for one never laid
        // out — until the next layout pass (the 2026-10-12 report: the list over the box and Launch). The card runs
        // that pass itself first (UIElement::UpdateLayout); without it the list would show for a frame at the old
        // place before its re-anchor round moved it.
        // Never throws: a failure is logged (Rule #18) and the list stays as the failure left it — closed when the
        // re-list failed (the Popup opens last), so a click in the box opens it again.
        void OpenPathPicker() noexcept;
        // True while the drop-down is open. Never throws (a failed read answers false).
        bool PathPickerOpen() const noexcept;
        // Re-fit an OPEN drop-down to a resized window on the next dispatcher tick (coalesced). Call from a
        // SizeChanged handler; never re-fits synchronously. Never throws (logged, the latch re-armed).
        void QueuePathPickerRelayout();
        // Re-anchor an OPEN drop-down under the box after the NEXT layout pass. Call right after the host moved what holds
        // the box — the side panel writes new offsets on its card's Popup. XAML places a popup's child at new offsets only
        // in the next layout pass (WinUI CPopupRoot::ArrangeOverride; the offset write only invalidates that arrange), so
        // a re-fit read now would anchor the list to the card's previous place. A no-op while the drop-down is closed
        // (every open re-anchors itself). Never throws: a failure is logged, and the list keeps its place.
        void ReanchorPathPickerAfterLayout() noexcept;
        // The box is about to leave the screen (the side panel's card closes): close the drop-down, latch the dismissal
        // and normalize the text — what the box's own blur does one tick later, done now so the caller reads the
        // normalized text at once. Never throws (logged).
        void DismissForHide() noexcept;
        // The box's current text, untrimmed. Empty when the box is not built. Never throws in practice.
        std::wstring BoxText() const;
        // Replace the box's text when it differs, put the caret at the end, and re-validate explicitly (the box may be
        // off the live tree, where TextChanged is unreliable). A no-op for identical text. A programmatic write: it never
        // opens the drop-down, even if the box holds focus when its (asynchronous) TextChanged arrives; an open drop-down
        // is re-listed for the new text.
        //   text   — the new text (a folder or a session id; not normalized here).
        //   throws — what a XAML property write throws on the UI thread (the hosts' callers are contained).
        void SetBoxText(const std::wstring& text);
        // Stop the Launch hover-menu timer, close an open Launch hover menu, drop the drop-down's re-anchor hook and close
        // an open drop-down (each step UI-thread-affine and guarded: a pool-thread teardown throws RPC_E_WRONG_THREAD
        // there, which is logged). After it, a hover over the Launch button opens nothing. Safe to call twice and from
        // the destructor.
        void Shutdown() noexcept;

        // Add the Agent Manager's six Button STATE brushes to `resources` — ButtonBackground / *PointerOver / *Pressed
        // and ButtonForeground / *PointerOver / *Pressed, the values AgentManagerContent seeds on its root — each one
        // only when the dictionary does not hold that key yet (a host's own seed wins). Why: under the forced-Dark island
        // theme the default {ThemeResource ButtonBackground*} brushes resolve to null, and a Button with a null
        // background is hit-testable only on its text and shows no hover. The bar seeds its drop-down panel with it (a
        // host may parent the drop-down outside any seeded subtree — the page Root()), and the side panel seeds its
        // card, so Launch, Fork and the drop-down rows look and click exactly as on the Agent Manager page.
        //   resources - the dictionary to fill (an element's Resources()).
        //   throws    - winrt::hresult_error when XAML refuses the dictionary write (never in practice; the callers'
        //               builds are contained).
        static void SeedButtonStateBrushes(const winrt::Windows::UI::Xaml::ResourceDictionary& resources);

    private:
        // Use Create: the bar must live in a std::shared_ptr before any handler can weak-capture it.
        explicit AgentLaunchBar(AgentLaunchBarHost host);

        // Build every XAML element and wire its handlers (called once, by Create, after the shared_ptr exists).
        // Throws what XAML element creation throws (Create's contract).
        void _Build();

        // --- The agent element + the launch actions (moved from AgentManagerContent.Launch.cpp) ---
        void _UpdateLaunchAgentButton();
        // THE KIND CHIP's face (kindMenu hosts; _UpdateLaunchAgentButton calls it): "● Claude ⌄" (the toggle's blue dot), "●
        // Codex ⌄" (the codex teal) or "<profile icon> <profile name> ⌄" — the name capped with an ellipsis, so a long profile
        // ("Developer Command Prompt for VS 2022 (2)") cannot push Launch off a narrow row. Throws what XAML element creation
        // throws (the callers are contained).
        void _UpdateKindChipFace();
        // Open THE KIND CHIP's menu under the chip: Claude and Codex (Codex only while host.spawnCodex is set), a separator,
        // then the shells of host.shellChoices (only while host.spawnShell is set) in Windows Terminal's new-tab menu order —
        // folders as submenus, the default profile bold, a check on the current kind. A fresh MenuFlyout per open (the list
        // can change between opens: a profile added in Windows Terminal). A pick goes to _PickLaunchKind. Never throws (a
        // failed open is logged; the chip stays as it was).
        void _ShowKindMenu() noexcept;
        // Append the shell entries of `choices` to `items` (one level; folders recurse into their submenu's items). Profiles
        // become check items; a pick calls _PickLaunchKind(Shell, the profile). Throws what XAML element creation throws
        // (contained by _ShowKindMenu).
        //   items   - the menu's or a submenu's item collection.
        //   choices - one level of the tree.
        void _AppendShellChoiceItems(const winrt::Windows::Foundation::Collections::IVector<winrt::Windows::UI::Xaml::Controls::MenuFlyoutItemBase>& items,
                                     const std::vector<::Agentmaster::LaunchShellChoice>& choices);
        // The kind chip's icon for a profile or folder (host.makeIcon), or null. Never throws (a host failure is logged).
        //   icon - the resolved icon source; "" = none.
        winrt::Windows::UI::Xaml::Controls::IconElement _MakeKindIcon(const std::wstring& icon) const noexcept;
        // A kind picked BY THE USER on the chip's menu: take it (_SetLaunchKind), repaint the chip, re-validate the box (the
        // Launch label and the session-id rules follow the kind), close a hover menu that offered the previous kind's models,
        // and tell the host (host.kindChanged). Never throws (each step logged on its own).
        //   kind    - the picked kind.
        //   profile - the picked profile (Shell only; null otherwise).
        void _PickLaunchKind(::Agentmaster::LaunchKind kind, const ::Agentmaster::LaunchShellChoice* profile) noexcept;
        // Take a kind: the kind, and for a shell its GUID, name and icon source (cleared for Claude / Codex). No repaint, no
        // notification (the callers do what their path needs). Throws std::bad_alloc only.
        void _SetLaunchKind(::Agentmaster::LaunchKind kind, const ::Agentmaster::LaunchShellChoice* profile);
        // The shells the host offers now (host.shellChoices), or an empty tree. Never throws (a host failure is logged).
        std::vector<::Agentmaster::LaunchShellChoice> _ShellChoices() const noexcept;
        // PRESETS (HARNESSES.md §8.2): the Launch button's hover menu — the launch-model picker (AgentModelMenu.h:
        // Default, Specify…, the launch models, then the visible presets). A HOVER opens it at once (2026-10-10; it
        // waited 450 ms before): the Launch button's PointerEntered calls this directly for a pointer that is not in
        // contact (a mouse with no button held, a hovering pen). A pointer that arrives IN contact (a touch, a pen
        // touching down) still waits the 450 ms hold (_launchHoverTimer), so a tap launches without the menu flashing.
        // Shown TransientWithDismissOnPointerMoveAway: no focus taken, closed once the pointer is 80 DIP away, and every
        // press that dismisses it is EATEN by XAML (the 2026-10-10 note here said every press passed through; the user's
        // double-click report of 2026-10-19 showed it does not) — the bar completes such a click itself
        // (_NoteLaunchMenuClosing, _OnLaunchButtonReleased). Offered only while the button launches a NEW Claude session
        // (not in Codex mode, not when the box holds a session id, not while the button is disabled), never after
        // Shutdown, and not while an eaten press waits for its release (_LaunchEatenPressPending). A pick launches
        // through _OnLaunch(target). Never throws (a failed open is logged).
        void _ShowLaunchMenu();
        // Close the Launch hover menu when one is open (ClickLaunch: a click is a decision; Shutdown: nothing of the bar
        // may stay open). Hide is asynchronous — the menu's Closed handler clears _launchMenu — so a hover right after
        // still finds it set and stacks nothing. Never throws: a failure (a torn-down menu, a pool-thread teardown) is
        // logged (Rule #18).
        void _CloseLaunchMenu() noexcept;
        // The hover menu is closing (its Closing event; its Closed event calls it too, as a belt). When the close is a
        // PRESS — the primary button is physically down (GetAsyncKeyState), or the pointer message XAML is processing is
        // the primary button going down (GetPointerInfo for the pointer last seen on Launch: on a busy UI thread the press
        // is processed after the physical release, and the button already reads up) — XAML's light dismiss ate it, and
        // the press is ARMED: its time and its screen point (the message's own point when it is the press, else the
        // cursor) are kept for _OnLaunchButtonReleased and the release watch, which turn it into a click if its release
        // lands on Launch. The watch starts here (_StartLaunchReleaseWatch). A close that is no press (a menu pick, Esc,
        // the pointer moving away, ClickLaunch's own close) arms nothing, and an arm already pending is kept (Closing
        // comes first with the press point; Closed comes later). Logs one [launchbar] line per arm. Never throws: a
        // failed read arms nothing, and the press stays eaten (as before).
        void _NoteLaunchMenuClosing() noexcept;
        // Record where the pointer is on Launch (its PointerEntered, and every PointerMoved it gets before the hover menu
        // takes the pointer): the screen pixel of this pointer message (GetPointerInfo; the cursor when that fails), the
        // same point in Launch's own DIPs (GetCurrentPoint), and the pointer's id (the one _NoteLaunchMenuClosing asks
        // GetPointerInfo about). The release watch maps screen points into Launch with it — the button does not move
        // while its menu is up, and the hover menu's light dismiss keeps every later move from reaching the button.
        // Never throws (a failed read leaves the previous sample).
        //   e - the pointer event raised on Launch.
        void _NoteLaunchPointerOnButton(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e) noexcept;
        // Start (or restart) the release watch for the press just armed: a DispatcherTimer every
        // kLaunchReleaseWatchIntervalMs on the UI thread (created on first use). Never throws (a failed start is logged;
        // the XAML release path still completes a release that reaches Launch).
        void _StartLaunchReleaseWatch() noexcept;
        // One tick of the release watch. Stops itself when no press is armed any more (ClickLaunch or the XAML release
        // consumed it, it aged out, Shutdown ran). While the primary button is down it waits; once it has read UP on
        // kLaunchReleaseWatchUpReads consecutive ticks — the XAML release, which input outranks the timer for, had its
        // chance — it consumes the arm and judges the click: the press and the release (the cursor now) must both lie on
        // Launch (_LaunchScreenPointOnButton), the button must be enabled and in the live tree, then ClickLaunch runs. Logs
        // the completion or the reason it declined. Never throws (logged).
        void _OnLaunchReleaseWatchTick() noexcept;
        // Does the screen point `p` (pixels) lie on Launch? Judged with the last pointer sample on Launch
        // (_NoteLaunchPointerOnButton): a point within kLaunchClickSlackPx of the sample is where the pointer rested on
        // Launch; any other point is mapped into Launch's DIPs (the sample's DIPs + the pixel delta / the island's
        // rasterization scale) and tested against the button's size with kLaunchClickSlackDips of slack.
        //   p - the screen point.
        // Returns false without a sample or a measured button. Never throws.
        bool _LaunchScreenPointOnButton(POINT p) const noexcept;
        // True while an eaten press is armed and younger than kLaunchEatenPressMaxMs. While it is, the hover menu does not
        // reopen (_ShowLaunchMenu): the release of that press finds the pointer over Launch again, and a menu reopened
        // there would eat the next press too — the reason only a double-click got through. Never throws.
        bool _LaunchEatenPressPending() const noexcept;
        // The Launch button's PointerReleased, registered with handledEventsToo (ButtonBase marks every release handled).
        // Completes an eaten press: when one is armed, this release is the primary button's, and the PRESS point lies on
        // Launch, the arm is dropped and ClickLaunch runs, as the button's Click would have. The press lies on Launch when
        // it is where this release is (within kLaunchClickSlackPx — XAML routed the release to Launch, so that point is
        // on it), else when the release point moved back by the screen delta (in DIPs, with the island's rasterization
        // scale) is inside the button. The release's screen point is its pointer message's own (GetPointerInfo), the
        // cursor when that fails. A release that Launch turned into a real Click finds no arm: ClickLaunch dropped it, and
        // ButtonBase raises Click in OnPointerReleased, which runs before this instance handler. A declined release
        // consumes the arm too (a press dragged onto Launch is no click, as for a plain Button). Logs one [launchbar] line
        // per completed or declined click. Never throws (logged; the release watch then judges the armed press).
        //   e - the release's event args (its position on Launch, the button that was released, its pointer's id).
        void _OnLaunchButtonReleased(const winrt::Windows::UI::Xaml::Input::PointerRoutedEventArgs& e) noexcept;
        // The Launch button's action. `target` (PRESETS): the hover menu's pick — "" = Default (a plain click), a model
        // id, or "@<presetId>" — handed to spawnClaude for a NEW session in the typed folder. A session id in the box
        // resumes that session on its own snapshot and ignores `target`. Throws what the host callbacks throw.
        //   target - the launch target ("" for a plain click).
        void _OnLaunch(const std::wstring& target = {});
        // "Create & Launch": ensure the typed working dir exists, creating it (and any missing parents) when it is a
        // not-yet-existing absolute path. Returns false (and shows a buttons-only error dialog) when the create failed,
        // so the caller aborts the launch. An existing dir is a no-op pass-through. Never throws (filesystem errors
        // arrive as an error_code; the dialog's failures are logged).
        //   dir     - the typed working dir (normalized here).
        //   returns - true when the dir exists now and the launch may proceed.
        bool _EnsureLaunchDirExists(const std::wstring& dir);
        // The Fork button (visible for a found session id) -> host.forkSession. Throws what the callback throws.
        void _OnForkFromBox();
        // Validate the box's content as a working dir OR a session id, painting the underline (green = a FOUND session
        // id; red = an unknown id or a dir that can't be used; amber = a dir Launch will create) and enabling the
        // Launch button (disabled on red) + the Fork button (shown only for a found session id).
        void _ValidateLaunchBox();
        // Resolve a session id to its (working dir, title): the registry first, the transcript's own cwd as the
        // fallback. Returns false when no dir could be found (the caller does nothing). Never throws in practice.
        //   id    - the bare session id.
        //   dir   - receives the working dir ("" on failure).
        //   title - receives the registry title ("" = derive one from the dir).
        bool _ResolveSessionDirTitle(const std::wstring& id, std::wstring& dir, std::wstring& title);
        // Move `dir` to the front of the shared recent-folders list (deduped with PathEq), cap it, and save the file.
        //   dir - the folder just launched / browsed to; "" is ignored.
        void _PushRecentDir(const std::wstring& dir);
        // Recent/known working dirs for the drop-down. `current` is the box text (excluded from the result). A
        // non-empty `query` (a bare token typed with no root path) switches the result from plain MRU order to
        // case-insensitive fuzzy matches ranked by Levenshtein closeness (closest first); an empty query keeps the
        // historical MRU order. Returns at most recentDirsLimit folders.
        std::vector<std::wstring> _CollectRecentDirs(const std::wstring& current, const std::wstring& query) const;

        // True when the host made this a FOLDER-PICKING bar (AgentLaunchBarHost::pickFolder is set — SIDE_PANEL.md §2l). Every
        // launch-only path asks it: the hover menu, Fork, resume, "Create & Launch", the recent-folders push of Browse….
        // Never throws.
        bool _PickMode() const noexcept { return static_cast<bool>(_host.pickFolder); }
        // Pick mode's half of _OnLaunch: the box's folder, normalized and trimmed, handed to host.pickFolder when it is an
        // absolute path (the button is disabled otherwise; this re-checks). The drop-down is closed first. Throws what the
        // host's callback throws (a click's own exposure).
        void _OnPickFolder();
        // Pick mode's half of _ValidateLaunchBox: an empty box or a text that is no absolute folder path (a bare word, a
        // relative path, a session id) = the button disabled (red underline, but none for an empty box); an absolute path on
        // disk = neutral and enabled; one not on disk = amber and enabled (sessions may still have worked there). Fork stays
        // hidden. Throws what a XAML property write throws.
        void _ValidatePickBox();
        // Pick mode's section of the drop-down (AgentLaunchBarHost::folderChoices): appends its header and one row per choice
        // that matches the box's text (see folderChoices), right under Browse…. A failing host callback lists no section
        // (logged). Throws what XAML element creation throws.
        //   current   - the box's text.
        //   queryMode - the text is a bare word (no root): the rows whose path CONTAINS it; else the rows under the typed path.
        void _AppendFolderChoices(const std::wstring& current, bool queryMode);
        // One row of that section: "● <path>   N sessions" — the dot in the folder's color, a click drills the box into the
        // folder (_PickPath, like a RECENT row). Transparent and focus-neutral like every drop-down row. Throws what XAML
        // element creation throws.
        winrt::Windows::UI::Xaml::Controls::Button _MakeFolderChoiceRow(const AgentLaunchFolderChoice& choice);

        // --- The path-picker drop-down (moved from AgentManagerContent.Launch.cpp) ---
        // A transparent, focus-neutral row: a click drills the box into `fullPath`. `branch` (RECENT rows) appends
        // "— <branch>". Throws what XAML element creation throws.
        winrt::Windows::UI::Xaml::Controls::Button _MakePathRow(const std::wstring& fullPath, const winrt::hstring& glyph, const winrt::hstring& displayText, const std::wstring& branch = {});
        // A "GIT WORKTREES" row — "<name> — <path> — <branch>". Mirrors _MakePathRow (transparent + focus-neutral);
        // a click drills the box into the worktree. Throws what XAML element creation throws.
        winrt::Windows::UI::Xaml::Controls::Button _MakeWorktreeRow(const std::wstring& fullPath, const std::wstring& name, const std::wstring& branch, bool isCurrent);
        // The "Browse…" row pinned to the TOP of the drop-down (the first option) — a native folder dialog whose pick
        // both fills the box AND joins the recents (_BrowseForLaunchDir). Throws what XAML element creation throws.
        winrt::Windows::UI::Xaml::Controls::Button _MakeBrowseRow();
        // Open the native folder dialog (deferred off the click tick) and drop the pick into the box + the recents.
        void _BrowseForLaunchDir();
        // Re-list the drop-down for the box's current text (Browse…, RECENT / RECENT MATCHES, GIT WORKTREES,
        // MATCHES / SUBFOLDERS, the empty-state hint). Throws what XAML element creation throws.
        void _RebuildPathPicker();
        // Clear the dismissal latch, re-fit, re-list and open the drop-down, then arm one re-anchor round. The box's own
        // focus / tap / typing handlers call it; OpenPathPicker is the hosts' guarded entry. Throws what XAML element
        // creation throws in the re-list (the Popup opens only after it, so a failed re-list leaves the list closed).
        void _OpenPathPicker();
        // Anchor the drop-down under the box and size it against the CURRENT window — the width rule (from the box's
        // left edge out to 90% of the host's width, 560-DIP floor; with host.pickerAnchorBelow instead that element's own left
        // edge and width) plus the HEIGHT CAP: the list grows with its rows up
        // to 90% of the window's height, but never past the window's bottom edge (less an 8-DIP gap). Why both height
        // limits: the list starts below the box, so on a short window a full 90% would run off the bottom, and an
        // overflowing popup is CLIPPED — its last rows AND the lower end of its scrollbar land outside the window, where
        // they can't be scrolled into view at all. So the bottom-edge clamp wins on a short window; a 120-DIP floor
        // (~Browse… + a header + two rows) only overrides it on a window too short to fit even that. "Window" = the
        // XAML island (XamlRoot().Size() — it fills the client area, tab row included), measured in the island
        // coordinates TransformToVisual(nullptr) yields. Never throws: the anchor, width and height steps are guarded
        // one by one and log via AgentLogCaughtException (Rule #18), each keeping its previous value. ⚠ It reads LIVE
        // layout: never call it synchronously from a SizeChanged / LayoutUpdated handler (mid-pass geometry is stale,
        // and mutating a parented Popup inside a layout pass is the E_LAYOUTCYCLE fail-fast the tab-strip tag badges
        // hit) — go through _QueuePathPickerRelayout instead. The anchor offsets are written only on a real move
        // (more than kPathPickerAnchorEpsilonDips): any offset write invalidates the popup root's arrange, so an
        // unchanged one would cost a layout pass for nothing.
        //   dx, dy  — optional: receive how far the anchor moved (DIPs; 0 when it did not). Null = not needed.
        //   returns — true when the anchor moved (an offset was written).
        bool _LayoutPathPicker(double* dx = nullptr, double* dy = nullptr);
        // Arm the one-shot "re-anchor after the next layout pass": a LayoutUpdated hook on the box that drops itself on
        // its first call and queues a re-fit (_QueuePathPickerRelayout) — the re-fit then reads the box where that pass
        // placed it. Never inside the handler itself (the E_LAYOUTCYCLE rule above). A no-op while the drop-down is
        // closed, after Shutdown, or when already armed (one pass serves every pending request). Never throws (logged;
        // the list keeps its place).
        void _ArmPathPickerReanchor() noexcept;
        // Drop the re-anchor hook, if armed (a close, Shutdown, or the hook's own first call). Never throws: a C++/WinRT
        // revoker ignores the remove's result.
        void _DisarmPathPickerReanchor() noexcept;
        // Write `text` into the box as a PROGRAMMATIC change: _programmaticTextPending records it first, so its
        // TextChanged (asynchronous) opens no drop-down. SetBoxText and a Browse… pick use it; typing never does.
        //   text   — the text to write (written as is; the caller decides on normalization and on the caret).
        //   throws — what the XAML Text write throws on the UI thread (the callers are contained).
        void _WriteBoxTextProgrammatically(const std::wstring& text);
        // Re-fit the OPEN drop-down to a resized window on the next dispatcher tick (via _LayoutPathPicker). A no-op
        // while the list is closed (every open re-fits anyway) or while a re-fit is already queued, so a drag-resize's
        // burst of SizeChanged events costs at most one re-fit per tick. Never throws: a failed enqueue (the
        // dispatcher shutting down with the window) is logged and RE-ARMS the queued latch — a latch left stuck would
        // silently stop the open list from ever following the window size again.
        void _QueuePathPickerRelayout();
        void _ClosePathPicker(); // close the drop-down Popup and drop its re-anchor hook (no latch change)
        // host.keepPickerOpen's answer. Never throws: a host failure is logged and reads as false (the drop-down closes).
        bool _KeepsPickerOpen() const noexcept;
        void _PickPath(const std::wstring& dir); // a row click: drive the box to `dir` (drilling into a folder) and keep it focused
        void _NormalizeCwdBox(); // platform-sensitive NormPath of the box (on commit / blur / pick / launch)

        // --- Host access (each one null-safe, so a missing callback is a no-op) ---
        // The host's registry, or null. Never throws (a throwing getter is logged and answers null).
        std::shared_ptr<::Agentmaster::SessionRegistry> _Registry() const noexcept;
        // AppSettings::recentDirsLimit through the host (0 when unknown — every caller maps 0 to 10). Never throws.
        uint32_t _RecentDirsLimitSetting() const noexcept;
        // AppSettings::launchModels through the host ("" when unknown). Never throws (logged, "").
        std::wstring _LaunchModelsSetting() const noexcept;
        // Show the host's "Claude not detected" notice. Never throws (a host failure is logged).
        void _ClaudeMissing() noexcept;
        // Tell the host the bar's width may have changed (host.layoutChanged). Never throws (logged): it also runs
        // from the noexcept scope guard at the end of _ValidateLaunchBox.
        void _NotifyLayoutChanged() noexcept;
        // Tell the host a launch / resume / fork was handed off (host.launched). Never throws (logged).
        void _NotifyLaunched() noexcept;
        // Tell the host the box text changed (host.textEdited). Never throws (logged).
        void _NotifyTextEdited() noexcept;

        AgentLaunchBarHost _host; // the surface's callbacks and anchors (see AgentLaunchBarHost)
        std::shared_ptr<AgentLaunchRecentDirs> _recentDirs; // MRU of launched working dirs (persisted) — the host's shared list, or a private one
        winrt::Windows::System::DispatcherQueue _dispatcher{ nullptr }; // host.dispatcher, or the creating thread's

        // The agent element before the box when it is a BUTTON: the kind chip (kindMenu hosts — its click opens the kind
        // menu) or the Claude<->Codex toggle (codexToggle hosts without kindMenu); null otherwise.
        winrt::Windows::UI::Xaml::Controls::Button _launchAgentBtn{ nullptr };
        // The fixed "● Claude" chip (hosts with neither kindMenu nor codexToggle; the folder card's "Folder" chip); null otherwise.
        winrt::Windows::UI::Xaml::Controls::Border _agentChip{ nullptr };
        // What Launch starts. Claude (the default, as before). Codex: the toggle flips to it, or the kind chip picks it — a
        // managed Codex in the typed dir. Shell: the kind chip picked a Windows Terminal profile (_shellGuid / _shellName /
        // _shellIcon). A fixed-chip bar stays Claude for its whole life.
        ::Agentmaster::LaunchKind _launchKind{ ::Agentmaster::LaunchKind::Claude };
        std::wstring _shellGuid; // Shell: the profile's braced GUID (host.spawnShell's argument); empty otherwise
        std::wstring _shellName; // Shell: the profile's name (the chip's label and Launch's "Open <name>"); empty otherwise
        std::wstring _shellIcon; // Shell: the profile's icon source (the chip's icon, through host.makeIcon); empty otherwise
        // The Claude target a plain Launch click starts a new session with (SetLaunchTarget): "" = Default.
        std::wstring _launchTarget;
        bool _launchSends{ false }; // SetLaunchSends: a first message is typed on the host's card
        // The kind chip's menu while it is open (null otherwise): a second click on the chip while it shows opens nothing new.
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _kindMenu{ nullptr };
        // Set by a PICK on the kind menu, consumed by the menu's Closed: the keyboard goes back to the box (the chip would keep
        // it, and the Enter meant to launch would open the menu again). A menu dismissed without a pick leaves focus alone.
        bool _kindPickFocusBox{ false };
        winrt::Windows::UI::Xaml::Controls::TextBox _cwdBox{ nullptr }; // the working dir / session id box
        winrt::Windows::UI::Xaml::Controls::StackPanel _cwdCol{ nullptr }; // [box / underline], the element a host places
        winrt::Windows::UI::Xaml::Controls::Border _cwdUnderline{ nullptr }; // validation underline (green=found session id, red=missing dir / unknown id, amber=will create, transparent=neutral)
        winrt::Windows::UI::Xaml::Controls::Button _launchBtn{ nullptr }; // "Launch Claude" (dir) / "Resume session" (a found session id); disabled on a red box
        winrt::Windows::UI::Xaml::Controls::Button _forkBtn{ nullptr }; // "Fork" — visible only when the box holds a FOUND session id
        // PRESETS: the 450 ms hold before the Launch button's menu opens for a pointer that arrives IN CONTACT (a touch,
        // a pen touching down, a mouse dragging in with a button held) — started on such a PointerEntered, stopped on
        // PointerExited and by a click, so a tap launches without the menu. A hover does not use it: it opens the menu
        // at once (2026-10-10). And the menu currently shown (non-null while open, so a second hover does not stack a
        // second menu).
        winrt::Windows::UI::Xaml::DispatcherTimer _launchHoverTimer{ nullptr };
        winrt::Windows::UI::Xaml::Controls::MenuFlyout _launchMenu{ nullptr };
        // An EATEN PRESS (_NoteLaunchMenuClosing): GetTickCount64 when a press closed the hover menu; 0 = none armed.
        // Dropped by ClickLaunch, by its completion (_OnLaunchButtonReleased) and by age (kLaunchEatenPressMaxMs).
        uint64_t _launchEatenPressTick{ 0 };
        // The press point, in screen pixels: the press message's own point (GetPointerInfo) when the close came while it was
        // processed, else the cursor at the close (GetCursorPos). The release maps it into Launch's own coordinates.
        int32_t _launchEatenPressX{ 0 };
        int32_t _launchEatenPressY{ 0 };
        // The armed press had already been released physically when the menu closed (only the pointer message said "down":
        // a busy UI thread). The release watch then needs no further "up" edge — the release came before the arm.
        bool _launchEatenPressReleasedAtArm{ false };
        // The RELEASE WATCH (SP-K1): a UI-thread DispatcherTimer that polls the physical primary button while a press is
        // armed and completes the click when the XAML release never reached Launch (_OnLaunchReleaseWatchTick). Null until
        // the first arm; its Tick holds only the bar's weak_ptr, and a tick that finds the bar gone stops its own timer.
        // Stopped by its own tick when nothing is armed, by ClickLaunch and by Shutdown.
        winrt::Windows::UI::Xaml::DispatcherTimer _launchReleaseWatch{ nullptr };
        // Consecutive watch ticks that read the primary button UP (reset by a "down" read); the judgment waits for
        // kLaunchReleaseWatchUpReads of them.
        uint32_t _launchReleaseWatchUps{ 0 };
        // The last pointer sample on Launch (_NoteLaunchPointerOnButton): valid once one was taken; the screen pixel of
        // that pointer message; the same point in Launch's own DIPs; the pointer's id (0 = none seen yet).
        bool _launchPointerSampleValid{ false };
        POINT _launchPointerSampleScreen{};
        winrt::Windows::Foundation::Point _launchPointerSampleLocal{};
        uint32_t _launchPointerId{ 0 };
        // GetTickCount64 of the last ClickLaunch; 0 = none yet. A ClickLaunch within the system double-click time of it is
        // ignored, so a double-click launches once.
        uint64_t _lastClickLaunchTick{ 0 };
        winrt::Windows::UI::Xaml::Controls::Primitives::Popup _pathPopup{ nullptr }; // the drop-down Popup (in host.popupHost)
        winrt::Windows::UI::Xaml::Controls::Border _pathPanelBorder{ nullptr }; // the drop-down's dark panel (the Popup's child)
        // The drop-down list's scroller. Its MaxHeight IS the list's height cap (the Border around it adds only fixed
        // padding + a 1-DIP edge): seeded 380 at build, then re-capped by _LayoutPathPicker at every open and window
        // resize (up to 90% of the window height). Write the cap ONLY there — a fixed value set anywhere else would
        // quietly win until the next open.
        winrt::Windows::UI::Xaml::Controls::ScrollViewer _pathScroll{ nullptr };
        winrt::Windows::UI::Xaml::Controls::StackPanel _pathListHost{ nullptr }; // the drop-down's rows
        bool _pathPickerUserDismissed{ false }; // Esc/Enter/blur dismiss the picker; (re)focusing/tapping the box clears it
        // True while a deferred window-resize re-fit of the open drop-down is queued (_QueuePathPickerRelayout) —
        // coalesces a drag-resize's SizeChanged burst to one re-fit per tick. Cleared by the queued tick BEFORE it
        // re-fits (so a resize landing after its reads still queues another) and on a failed enqueue; if it ever stuck
        // true, the open list would stop following the window size.
        bool _pathPickerRelayoutQueued{ false };
        // How focus last ARRIVED at the box, recorded by its GettingFocus (raised synchronously, with the input mode as
        // it was: Programmatic stays Programmatic). GotFocus reads and clears it. Why not GotFocus's own FocusState():
        // XAML coerces a programmatic focus before GotFocus (WinUI CFocusManager::UpdateFocus → CoerceFocusState:
        // Programmatic becomes Pointer after a mouse / touch / pen input, Keyboard after a key). So the side panel card's
        // Focus(Programmatic), right after the "+" click, read as Pointer: the drop-down opened on every "+" — against
        // the user's choice of that time (the cursor in the box, the list closed until a click or a key) — and before
        // the card was laid out at its place, which anchored it over the box and Launch (the user's report, 2026-10-12).
        // Since 2026-10-19 the card opens its list ON PURPOSE (OpenPathPicker), after a layout pass that places it; a
        // programmatic focus still opens nothing, because a focus cannot know whether its box is laid out yet (and a
        // Browse… refocus must leave a closed list closed).
        // Unfocused = no GettingFocus since the last GotFocus (a re-focus of the focused box raises none): GotFocus then
        // falls back to FocusState(), the old read.
        winrt::Windows::UI::Xaml::FocusState _cwdBoxFocusArrival{ winrt::Windows::UI::Xaml::FocusState::Unfocused };
        // A PROGRAMMATIC text write (_WriteBoxTextProgrammatically) whose TextChanged has not arrived yet: the text written.
        // TextChanged is ASYNCHRONOUS (WinUI CTextBox::UpdateTextProperty raises it through the event queue, not
        // synchronously), so it can arrive after a focus — the card copies the Agent Manager's text, opens, then focuses
        // its box — and the handler took the write for typing and opened the drop-down. The next TextChanged consumes it:
        // when the box still holds exactly this text, the change is the write — validated and mirrored as always, an OPEN
        // list re-listed — and it opens no drop-down. A write whose TextChanged never comes (the box off the live tree)
        // is cleared by the next edit, whose text differs.
        std::optional<std::wstring> _programmaticTextPending;
        // The one-shot re-anchor hook (_ArmPathPickerReanchor): a LayoutUpdated registration on the box, alive only from
        // an open / a host move until the layout pass that follows it. LayoutUpdated runs after EVERY layout pass of the
        // UI thread (all windows), so a hook left registered would cost a call per pass for nothing.
        winrt::Windows::UI::Xaml::FrameworkElement::LayoutUpdated_revoker _pathPickerReanchorRevoker{};
        bool _pathPickerReanchorArmed{ false }; // the hook above is registered
        // Set by the hook when it queues its re-fit, consumed by that re-fit: tells a re-anchor round from a window-resize
        // re-fit (only a re-anchor round that MOVED the list is logged).
        bool _pathPickerReanchorDue{ false };
        // Re-anchor rounds since the last open or host request. A re-fit that still MOVED the list arms one more round
        // (the layout pass that ran may have been another window's on this UI thread); kPathPickerReanchorMaxRounds caps
        // it, so a list can never chase a box forever.
        uint8_t _pathPickerReanchorRounds{ 0 };
        bool _shutDown{ false }; // Shutdown ran: a second call (the destructor's) does nothing
    };
}
