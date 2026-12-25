// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the ROWS the two launch dialogs share (AI_TITLES.md §14; TAB_STRIP.md "The + button: the launcher"; HOOKS.md
// "Interrupted turns"): the new-session card (the launcher both "+" buttons and every "Open New Session Here…" open,
// TerminalPage.AgentSidePanel.cpp) and the fork dialog (TerminalPage.AgentLaunchDialogs.cpp).
//
//   MESSAGE  [ First message (optional)                     ]     Enter launches and sends it, Shift+Enter starts a new line
//   TITLE    [ ✦ best suggested title, dim        [Tab]  ⟳ ]     Tab takes it as text; typing replaces it; ⟳ writes three new ones
//            ( ✦ second title )  ( ✦ third title )                a click puts that one in the box
//   MODEL    ( Default ) ( Opus … ) ( Specify… )                  AgentFillTargetPills: the launcher's own pills
//   PRESET   ( … )
//
// AgentOpeningFields is the first two rows: the boxes, the suggested titles and their pills, the requests to the titler and their
// timing. What the box shows, which pill is lit and what a launch does with the title are decided by the pure TitleChoices
// (AgentMaster/TitleSuggest.h, harness-tested); this class draws it. A dialog keeps ONE for its life and calls Open / Close around
// each showing, then Take() when the user launches: the SessionOpening it returns carries the title, the message and — when the
// titles are still being written — the request itself, which then lands on the open tab.
//
// THE RULES THIS CODE KEEPS
//   - A launch never waits for the model (Take takes what is there), and a title the user typed or picked is never replaced.
//   - Titles are asked for by themselves only while AppSettings::aiTitleOtherSessions is on (AgentOpeningFieldsHost::autoTitles):
//     a fork's guess when its dialog opens, titles from the message once it stood still. ⟳ asks whatever the switch says.
//   - ⟳ goes on with the claude that wrote the titles on screen: one more message in the same conversation, "3 more" (the user's
//     request of 2026-12-25; TitleSuggestRequest::continues). That claude waits as long as the dialog keeps the ticket of those
//     titles (_answered), so every way out of them must drop it (_DropAnswered): it holds ~200 MB.
//   - A new session with no message is never guessed at by itself: nothing but its folder is known, and the replay of 2026-12-25
//     over 16 real sessions found no such guess right.
//   - Enter and Escape belong to the DIALOG, which acts on their key-up (the AgentModelPrompt.h rule: the rest of the keystroke
//     must not reach the terminal that takes the keyboard next). These boxes only keep Shift+Enter, and Tab in the title box.
//   - Every handler holds the object weakly: it owns the elements, and the elements own the handlers.
//
// Include from .cpp units that include pch.h first. UI thread only, except the titler's answer, which hops here by itself.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "AgentMaster/SessionOpening.h" // SessionOpening: what Take hands to the launch
#include "AgentMaster/SessionTitler.h" // TitleSuggestRequest / TitleSuggestAnswer
#include "AgentMaster/TitleSuggest.h" // TitleChoices: what the box and the pills show

namespace winrt::TerminalApp::implementation
{
    class AgentTitlePulse; // AgentAmbientAnimation.h

    // The label column of a launch dialog's rows, in DIPs: wide enough for "MESSAGE" at 10.5 px with its letter spacing. The same
    // number as the launcher card's own MODEL / PRESET rows (kLauncherLabelColumnPx), so all four rows start on one line.
    inline constexpr double kAgentLaunchLabelColumnPx = 58.0;

    // An empty panel that lays its children out left to right and starts a new line when the next one does not fit (UWP XAML has
    // none). Every child keeps its own size; one wider than the line gets a line of its own at the line's width; a collapsed one
    // takes no room.
    //   returns - the panel. Give it a Width where it is measured without a limit (inside a Popup): it would put all on one line.
    //   throws  - winrt::hresult_error when XAML refuses the element; std::bad_alloc.
    winrt::Windows::UI::Xaml::Controls::Panel AgentMakeWrapPanel();

    // One row of a launch dialog: a small letter-spaced caption in the label column and `content` beside it.
    //   caption      - the caption ("MESSAGE").
    //   captionTop   - the caption's top margin in DIPs, so it stands level with the content's first line of text.
    //   content      - the content; it stretches over the rest of the row.
    //   automationId - the row's id (E2E_TESTING.md §6.3).
    //   returns      - the row.
    //   throws       - winrt::hresult_error when XAML refuses an element; std::bad_alloc.
    winrt::Windows::UI::Xaml::Controls::Grid AgentMakeLaunchRow(const wchar_t* caption, double captionTop, const winrt::Windows::UI::Xaml::FrameworkElement& content, std::wstring_view automationId);

    // What the MODEL and PRESET pills of a launch dialog show and do.
    struct AgentTargetPillsSpec
    {
        std::wstring idStem; // the pills' ids start with it: "am.launcher" -> "am.launcher.model.default"
        std::wstring launchModels; // AppSettings::launchModels ("Display name | model-id" lines)
        std::wstring target; // the lit pill: "" = Default, a model id, or "@<presetId>"
        std::wstring customModel; // a model typed into Specify… for this launch: a pill of its own ("" = none)
        std::wstring defaultTip; // the Default pill's tooltip: what a launch without a pick runs on
        std::function<void(const std::wstring& target)> pick; // a pill was clicked (on the click's own tick: re-light on a later one)
        std::function<void()> specify; // "Specify…" was clicked
        std::function<void()> addPresets; // "Add presets…" was clicked (shown only while the user has no preset at all)
    };

    // The inputs of AgentFillTargetPills as one string: a caller that keeps the last one rebuilds only when it changed.
    //   spec    - the pills.
    //   returns - the signature.
    //   throws  - std::bad_alloc; what reading the presets throws.
    std::wstring AgentTargetPillsSignature(const AgentTargetPillsSpec& spec);

    // Fills the two panels with the pills: Default, each launch model, the model typed into Specify…, Specify…, and each visible
    // preset — or one "Add presets…" while the user has none. A pill never takes the keyboard: the caret stays in its box, so
    // Enter still launches.
    //   models  - the MODEL row's panel (emptied first).
    //   presets - the PRESET row's panel (emptied first; it may stay empty: hide the row then).
    //   spec    - the pills. Its callbacks are kept by the pills: hold the dialog weakly in them.
    //   throws  - winrt::hresult_error when XAML refuses an element; std::bad_alloc.
    void AgentFillTargetPills(const winrt::Windows::UI::Xaml::Controls::Panel& models, const winrt::Windows::UI::Xaml::Controls::Panel& presets, const AgentTargetPillsSpec& spec);

    // What the MESSAGE and TITLE rows need from the dialog that shows them. Every callback runs on the UI thread and must hold the
    // dialog weakly.
    struct AgentOpeningFieldsHost
    {
        bool fork{ false }; // the fork dialog (else the new-session card): the words, and what a guess is made from
        std::wstring idStem; // "am.launcher" / "am.fork"
        winrt::Windows::System::DispatcherQueue dispatcher{ nullptr }; // the UI thread's: the titler answers on a thread of its own
        // What a request for titles goes on besides the message: the folder, the automatic name, the source of a fork, the tab the
        // user came from. Asked at each request, so it names the folder as the box shows it then. The message and the titles
        // offered before are filled in here.
        std::function<::Agentmaster::TitleSuggestRequest()> facts;
        std::function<bool()> autoTitles; // AppSettings::aiTitleOtherSessions now: may titles be asked for without a click?
        std::function<void()> messageChanged; // the message went from nothing to something, or back: the dialog's words follow
        // The rows' height changed (a title with a second line, pills on a second line): the dialog re-places itself. Called on a
        // clean dispatcher tick, never inside a layout pass.
        std::function<void()> resized;
    };

    // The MESSAGE and TITLE rows of one launch dialog (the file header).
    class AgentOpeningFields final : public std::enable_shared_from_this<AgentOpeningFields>
    {
    public:
        // Builds both rows with their handlers.
        //   host    - the dialog (moved in).
        //   returns - the rows (never null).
        //   throws  - winrt::hresult_error when XAML refuses an element; std::bad_alloc.
        static std::shared_ptr<AgentOpeningFields> Create(AgentOpeningFieldsHost host);

        // Runs Shutdown (noexcept).
        ~AgentOpeningFields();

        AgentOpeningFields(const AgentOpeningFields&) = delete; // one object per set of elements
        AgentOpeningFields& operator=(const AgentOpeningFields&) = delete;

        // The two rows, to place in the dialog's column (MESSAGE first). Never null after Create.
        winrt::Windows::UI::Xaml::Controls::Grid MessageRow() const noexcept { return _messageRow; }
        winrt::Windows::UI::Xaml::Controls::Grid TitleRow() const noexcept { return _titleRow; }
        // The two boxes, for the dialog's keyboard focus. Never null after Create.
        winrt::Windows::UI::Xaml::Controls::TextBox MessageInput() const noexcept { return _messageBox; }
        winrt::Windows::UI::Xaml::Controls::TextBox TitleInput() const noexcept { return _titleBox; }

        // The dialog opens: both boxes start empty, the title box shows `automaticTitle`, and a fork's guess is asked for (with the
        // switch on). What the user had typed when the dialog closed without a launch and without Escape a moment ago
        // (kKeepTypedMs), or what a refused launch gave back (PutBack), stands in the boxes again.
        //   automaticTitle - the name the launch gives by itself.
        //   about          - what the dialog is about: typed text comes back only for the same thing (the fork dialog: the session
        //                    forked; the new-session card: "", its message fits any folder).
        //   returns        - true when typed text was put back: the dialog then puts the caret into the message box, where the user
        //                    sees what Enter would send.
        //   throws         - what a XAML write throws (the callers contain it); std::bad_alloc.
        bool Open(const std::wstring& automaticTitle, const std::wstring& about = {});
        // The folder changed, and with it the automatic name.
        //   automaticTitle - the name now.
        //   throws         - as Open.
        void SetAutomaticTitle(const std::wstring& automaticTitle);
        // The dialog closed. The request on its way is dropped.
        //   keepTyped - the user did not ask to throw it away (a click elsewhere, a tab switch): the next Open puts it back.
        //               False for Escape, Cancel and a launch.
        void Close(bool keepTyped) noexcept;
        // The width of the content beside the label column, in DIPs: a dialog inside a Popup is measured without a limit, so
        // nothing would wrap by itself. Written on a change only.
        //   width  - the width.
        //   throws - what a XAML write throws.
        void SetContentWidth(double width);

        // Is a first message typed (anything but blanks)?
        bool HasMessage() const noexcept { return !_message.empty(); }
        // Is `source` one of the two boxes? The dialog launches on an Enter there (without Shift: that starts a new line).
        //   source - a key event's OriginalSource.
        bool IsInput(const winrt::Windows::Foundation::IInspectable& source) const noexcept;
        // The launch: the title and the message as the session opens with them, and the title request that still has to land on it.
        // The dialog calls Close(false) afterwards, which no longer touches that request.
        //   returns - the opening.
        //   throws  - std::bad_alloc.
        ::Agentmaster::SessionOpening Take();
        // The launch Take was for opened no tab (a preset without its key, no Claude Code): what the user typed must not be lost,
        // so it stands in the boxes at the next Open about the same thing. A dialog that is open again by now keeps what it shows.
        //   opening - what Take returned: its message, and the title when the user had typed one.
        //   about   - as at that Open.
        //   returns - nothing.
        //   throws  - std::bad_alloc.
        void PutBack(const ::Agentmaster::SessionOpening& opening, const std::wstring& about);
        // Stops everything that could still run (the timer, a request, the pulses). Safe to call twice; the destructor calls it. Each
        // step is guarded, because a page can be destroyed on a pool thread, where UI objects refuse the call.
        void Shutdown() noexcept;

    private:
        // How long typed text is kept after a dialog closed without a launch or an Escape: the user went to look something up. Past
        // it the text is dropped, so a stale message can never be sent into another session.
        static constexpr uint64_t kKeepTypedMs = 10 * 60 * 1000;

        // Use Create: the handlers need the shared_ptr.
        explicit AgentOpeningFields(AgentOpeningFieldsHost host);

        void _Build(); // every element and its handlers, once; throws as Create
        void _BuildMessageRow();
        void _BuildTitleRow();

        void _OnMessageChanged(); // the message box's text changed: the words, the pause before the next request
        void _OnTitleTyped(); // the title box's text changed
        bool _DimTitleCanBeTaken() const; // a suggested title stands dim in the empty box (an automatic name is not offered)
        void _TakeDimTitle(); // Tab in the title box: the dim title becomes the box's text
        void _PickPill(const std::wstring& title); // a click on a pill below the box
        void _RefreshTitles(); // a click on ⟳
        // Asks the titler for titles now; a request on its way is dropped first.
        //   refresh - the user asked for NEW titles: none offered before may come back, and the claude that wrote those on screen is
        //             the one asked. False: another message is asked about, which that claude knows nothing of; it ends.
        void _Ask(bool refresh);
        void _DropRequest() noexcept; // forgets the request on its way (its claude ends)
        void _DropAnswered() noexcept; // lets the claude that waits for ⟳ end; the titles on screen stay
        void _OnAnswer(uint64_t ticket, const ::Agentmaster::TitleSuggestAnswer& answer); // an answer, on the UI thread
        void _StartPause(); // (re)starts the wait for the message to stand still
        void _StopPause() noexcept;
        void _OnPauseOver();
        ::Agentmaster::TitleSuggestRequest _MakeRequest(bool refresh) const; // the host's facts + the message + what was offered
        bool _AutoTitles() const noexcept; // the host's switch; false when it cannot be read

        void _Paint(); // draws what _choices says: the dim title, the sparkle, "Tab", ⟳, the pills, the pulses
        void _PaintPills();
        void _PaintPulses();
        void _NoteResized() noexcept; // tells the dialog on a later tick, coalesced

        AgentOpeningFieldsHost _host;
        ::Agentmaster::AiTitle::TitleChoices _choices; // what the box and the pills show, and what a launch does with it
        std::wstring _message; // the message box's text, normalized (NormalizeOpeningMessage)

        // How long a request may be on its way before a click on ⟳ gives it up for a new one. Titles take 1-3 s: until then such a click
        // only waits for them, because throwing them away would bring the user the same thing later.
        static constexpr uint64_t kWritingIsLateMs = 8 * 1000;

        uint64_t _ticket{ 0 }; // the request on its way (0 = none)
        uint64_t _ticketTick{ 0 }; // when it was started (GetTickCount64)
        std::wstring _ticketMessage; // the message it was started with ("" = a guess)
        uint64_t _answered{ 0 }; // the request whose claude waits for ⟳ (0 = none): the one that wrote the newest titles
        std::wstring _askedMessage; // the message titles were last asked for: an unchanged one is not asked again
        size_t _messageRequests{ 0 }; // requests made because the message changed: the pause grows with them
        std::wstring _why; // why the last request brought nothing: ⟳'s tooltip says it ("" = it did, or none was made)

        bool _open{ false }; // between Open and Close
        bool _shutDown{ false };
        bool _resizeQueued{ false }; // a _NoteResized tick is queued
        std::wstring _about; // what the dialog is open for (Open's `about`)
        std::wstring _takenTitle; // the user's own title at the last Take ("" = it was a suggestion): what PutBack may put back
        std::wstring _keptMessage; // typed text kept over a close (kKeepTypedMs)
        std::wstring _keptTitle;
        std::wstring _keptAbout; // what it was typed about
        uint64_t _keptTick{ 0 }; // when it was kept (GetTickCount64; 0 = nothing kept)

        winrt::Windows::UI::Xaml::Controls::Grid _messageRow{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBox _messageBox{ nullptr };
        winrt::Windows::UI::Xaml::Controls::Grid _titleRow{ nullptr };
        winrt::Windows::UI::Xaml::Controls::StackPanel _titleColumn{ nullptr }; // the title box over the pills
        winrt::Windows::UI::Xaml::Controls::Grid _titleCell{ nullptr }; // the box with what is drawn over it
        winrt::Windows::UI::Xaml::Controls::TextBox _titleBox{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock _dimTitle{ nullptr }; // the suggested (or automatic) title, over the empty box
        winrt::Windows::UI::Xaml::Controls::FontIcon _sparkle{ nullptr }; // marks a suggested title
        winrt::Windows::UI::Xaml::Controls::Border _tabChip{ nullptr }; // "Tab": the key that takes the title
        winrt::Windows::UI::Xaml::Controls::Button _refresh{ nullptr }; // ⟳
        winrt::Windows::UI::Xaml::Controls::FontIcon _refreshGlyph{ nullptr };
        winrt::Microsoft::UI::Xaml::Controls::ProgressRing _refreshRing{ nullptr }; // stands in for the glyph while titles are written (WinUI's: a Composition spin)
        winrt::Windows::UI::Xaml::Controls::Panel _pills{ nullptr };
        std::wstring _pillsSignature; // the pills as last built: an unchanged list keeps its elements
        std::shared_ptr<AgentTitlePulse> _dimPulse; // the dim title pulses while new titles are written
        std::vector<std::shared_ptr<AgentTitlePulse>> _pillPulses; // and so does each pill (by its index)
        winrt::Windows::UI::Xaml::DispatcherTimer _pause{ nullptr }; // the message must stand still this long (built on first use)
        double _contentWidth{ 0.0 }; // SetContentWidth's value as last written
    };
}
