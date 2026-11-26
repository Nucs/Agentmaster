// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster TerminalPage implementation — the TRANSCRIPT OVERLAY's page side.
// Same class (TerminalPage, declared in TerminalPage.h), a same-class partial TU like the other
// TerminalPage.Agent*.cpp files (the upstream TabManagement.cpp pattern), so TerminalPage.cpp stays
// close to upstream.
// ======================================================================================
//
// The overlay itself (AgentTranscriptOverlay.{h,cpp}) is self-contained: it renders, lays out, keeps
// its own focus and closes itself on Esc / a click outside / its ✕. What only the PAGE can do lives
// here:
//   * build it once into this window's Root (_EnsureTranscriptOverlay) and give it the focus hand-back;
//   * open it from every menu — the WT tab menu (TerminalPage.cpp's ShowTranscriptRequested wiring),
//     the Agent Manager's session / external menus (_WireAgentManagerContent), the per-tab badge and
//     the summary panels (_AttachClaudeOverlay / the side panel) — resolving a managed session's
//     facts from the registry (_ShowTranscriptOverlay*);
//   * F4 (TRANSCRIPT_OVERLAY.md §3m): the agentShowSessionTranscript action's handler — the focused
//     tab's transcript, the tab menu's Show Transcript without the menu; F4 again closes the view; on
//     a tab with no managed session the key passes through to the shell (the F3 note action's rule).
//     Its key routing while the view is open lives in TerminalPage.cpp (_ManagerPaneNavPreviewKeyDown);
//   * close it when a tab moves or the selection changes (_CloseTranscriptOverlay, called from the
//     tab-switch funnel, _TryMoveTab and the drag gesture) — the user's "moving a tab closes it".

#include "pch.h"
#include "TerminalPage.h"

#include "AgentTranscriptOverlay.h" // the overlay class (complete type for _transcriptOverlay)
#include "AgentCatchLog.h" // AgentLogCaughtException — Rule #18 forensics
#include "AgentMaster/ClaudeSpawn.h" // LogNav / ShortId
#include "AgentMaster/SessionRegistry.h" // the managed session's kind / rollout id / title

using namespace winrt::Windows::UI::Core; // CoreDispatcherPriority

namespace winrt::TerminalApp::implementation
{
    void TerminalPage::_EnsureTranscriptOverlay()
    {
        if (_transcriptOverlay)
        {
            return;
        }
        auto overlay = winrt::make_self<implementation::AgentTranscriptOverlay>();
        overlay->Attach(Root());
        // After the overlay closes ITSELF (Esc, a click outside, its ✕) — or the page closes it — the
        // keyboard goes back to what is on screen: the focused tab's terminal, or the Agent Manager page.
        // Weak: the overlay is a member of this page and must not keep it alive.
        overlay->SetClosedHandler([weak = get_weak()]() {
            if (const auto page = weak.get())
            {
                page->_FocusCurrentTab(true);
            }
        });
        // TRANSCRIPT_OVERLAY.md §3n: the overlay's full-screen view takes the whole MONITOR — the window follows it into
        // Windows Terminal's own full screen and back. Weak, like the closed handler; the page applies it a tick later.
        overlay->SetFullScreenHandler([weak = get_weak()](bool on) {
            if (const auto page = weak.get())
            {
                page->_SetTranscriptWindowFullscreen(on); // noexcept
            }
        });
        _transcriptOverlay = overlay;
    }

    void TerminalPage::_ShowTranscriptOverlay(const std::wstring& sessionId, bool codex, const std::wstring& codexRolloutId, const std::wstring& title, std::wstring_view origin)
    {
        try
        {
            TranscriptOverlaySource request;
            request.sessionId = sessionId;
            request.codex = codex;
            request.codexRolloutId = codexRolloutId;
            request.title = title;
            // Claude only: the fork link, read HERE — every menu (tab, session, badge, side panel) funnels
            // through this function — so a fork with no messages yet shows the conversation it was forked
            // from instead of "nothing to show". An external row's id is unknown to the registry (or names
            // a record with no link), which leaves the field empty.
            if (!codex && _sessionRegistry)
            {
                if (const auto info = _sessionRegistry->GetWithoutQueue(sessionId))
                {
                    request.forkParentId = info->forkParentId;
                }
            }
            const std::wstring originText{ origin };
            // DEFERRED one tick: every caller is a menu item's Click, and a closing MenuFlyout hands focus
            // back to its target as it goes — that hand-back must land BEFORE the overlay takes focus, or
            // it would pull the keyboard straight back out of it (the tag editor's _OpenTagEditorAt recipe).
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), source = std::move(request), originText]() {
                // A throw escaping a dispatcher item is a crash: contain it (the overlay simply doesn't open).
                try
                {
                    const auto page = weak.get();
                    if (!page)
                    {
                        return;
                    }
                    page->_EnsureTranscriptOverlay();
                    ::Agentmaster::LogNav(L"transcript-show " + ::Agentmaster::ShortId(source.sessionId) +
                                          (source.codex ? L" codex" : L"") + L" (from " + originText + L")");
                    // At the level the user last picked, in any window (settings.json, read by the overlay
                    // as it opens) — Default until a first pick.
                    page->_transcriptOverlay->Show(source, AgentTranscriptOverlay::kRememberedLevel);
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_ShowTranscriptOverlay open");
                }
            });
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ShowTranscriptOverlay");
        }
    }

    void TerminalPage::_ShowTranscriptOverlayForSession(const std::wstring& sessionId, std::wstring_view origin)
    {
        try
        {
            if (sessionId.empty())
            {
                return;
            }
            bool codex = false;
            std::wstring codexRolloutId;
            std::wstring title;
            if (_sessionRegistry)
            {
                if (const auto info = _sessionRegistry->Get(sessionId))
                {
                    codex = info->kind == ::Agentmaster::AgentKind::Codex;
                    codexRolloutId = info->codexSessionId;
                    title = info->title;
                }
            }
            _ShowTranscriptOverlay(sessionId, codex, codexRolloutId, title, origin);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ShowTranscriptOverlayForSession");
        }
    }

    void TerminalPage::_CloseTranscriptOverlay(std::wstring_view reason) noexcept
    {
        // restoreFocus=true even though the PAGE is closing it: while open, the overlay's focus guard
        // refuses focus moves to the page behind it — including the one the closing tab switch itself
        // just made (_UpdatedSelectedTab focuses the new tab before _ApplyAgentTabSelection runs us). The
        // hand-back (_FocusCurrentTab) gives that focus to the tab / the Manager page now. A no-op when
        // the overlay is closed, so the funnel's every-switch call costs nothing.
        if (_transcriptOverlay && _transcriptOverlay->IsOpen())
        {
            _transcriptOverlay->Close(reason, true);
        }
    }

    bool TerminalPage::_TranscriptOverlayIsOpen() const noexcept
    {
        return _transcriptOverlay && _transcriptOverlay->IsOpen();
    }

    bool TerminalPage::_DismissTranscriptLevelGuide() noexcept
    {
        // The overlay owns the guide and its open state; DismissLevelGuide is noexcept and answers false
        // when the overlay is closed or no guide is open.
        return _transcriptOverlay && _transcriptOverlay->DismissLevelGuide();
    }

    // ===== the transcript's full screen (TRANSCRIPT_OVERLAY.md §3n) =========================================

    void TerminalPage::_ToggleTranscriptFullScreen() noexcept
    {
        // The overlay checks that it is open (ToggleFullScreen is noexcept); the reason names the ACTION, since the key may be
        // rebound (F11 and alt+enter by default).
        if (_transcriptOverlay)
        {
            _transcriptOverlay->ToggleFullScreen(L"toggleFullscreen");
        }
    }

    bool TerminalPage::_LeaveTranscriptFullScreen() noexcept
    {
        // noexcept; false when the overlay is closed or shows the card, so the caller's Esc closes it instead.
        return _transcriptOverlay && _transcriptOverlay->LeaveFullScreen(L"esc");
    }

    void TerminalPage::_SetTranscriptWindowFullscreen(bool want) noexcept
    {
        auto& state = _transcriptWindowFullscreen;
        state.wanted = want; // the latest wish wins: the tick reads it when it runs, never a value captured now
        if (state.tickQueued)
        {
            return; // a tick is already on its way and will apply this wish too (coalescing rapid flips)
        }
        try
        {
            // Normal priority, like the overlay's own open tick: after the input or the close that asked, before the next
            // frame's layout settles, so the transcript and the window change together to the eye.
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak()]() {
                if (const auto page = weak.get())
                {
                    page->_ApplyTranscriptWindowFullscreen(); // noexcept
                }
            });
            state.tickQueued = true; // only once queued: a failed enqueue leaves the next wish free to try again
        }
        catch (...)
        {
            // Rule #18. Recovery: the window keeps its mode until the next flip queues a tick (the transcript still fills the
            // page, or the card, as the overlay shows it).
            ::Agentmaster::AgentLogCaughtException(L"_SetTranscriptWindowFullscreen");
        }
    }

    void TerminalPage::_ApplyTranscriptWindowFullscreen() noexcept
    {
        auto& state = _transcriptWindowFullscreen;
        state.tickQueued = false; // first: a wish arriving during the work below queues a fresh tick
        try
        {
            if (state.wanted && !state.held)
            {
                state.held = true;
                state.windowWasFullscreen = _isFullscreen;
                if (state.windowWasFullscreen)
                {
                    // The user's own full screen (F11 before the transcript): nothing to take, nothing to give back later.
                    ::Agentmaster::LogNav(L"transcript-fullscreen window was already full screen (left as it is)");
                    return;
                }
                // The window's geometry FIRST, while it still is as the user had it: what its record saves until the window
                // is given back (_TranscriptHoldsWindowFullscreen). A failed capture keeps the record's last saved geometry
                // instead (the capture's own fallbacks), never the full-screen one.
                try
                {
                    state.geometryBefore = _CaptureWindowRecord().geometry;
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_ApplyTranscriptWindowFullscreen geometry");
                    state.geometryBefore = _windowRecord.geometry;
                }
                SetFullscreen(true); // F11's own path: hides the tab row, raises FullscreenChanged -> the window takes its monitor
                ::Agentmaster::LogNav(L"transcript-fullscreen window full screen");
            }
            else if (!state.wanted && state.held)
            {
                state.held = false;
                // Give back only what the transcript took: a window the user had made full screen stays so, and one that left
                // full screen meanwhile is not touched.
                const bool restore = !state.windowWasFullscreen && _isFullscreen;
                state.windowWasFullscreen = false;
                state.geometryBefore.reset();
                if (restore)
                {
                    SetFullscreen(false); // the window goes back exactly as it was (IslandWindow keeps its pre-full-screen place)
                    ::Agentmaster::LogNav(L"transcript-fullscreen window restored");
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: `held` says what was reached; the next flip reconciles the window with the transcript again.
            ::Agentmaster::AgentLogCaughtException(L"_ApplyTranscriptWindowFullscreen");
        }
    }

    bool TerminalPage::_TranscriptHoldsWindowFullscreen() const noexcept
    {
        // geometryBefore exists only while the transcript made the window full screen (not when the user had first).
        return _transcriptWindowFullscreen.held && _transcriptWindowFullscreen.geometryBefore.has_value();
    }

    // ===== F4: the agentShowSessionTranscript action ========================================================

    // The agentShowSessionTranscript action (F4 by default, after F2's rename and F3's note — the user's
    // request of 2026-11-26: "Set F4 as default to opening the transcript of current claude tab we are
    // focused on (same as right click menu context on tab and Show Transcript)"). A TOGGLE:
    //   * the view is closed — open it on the FOCUSED tab's managed session, exactly as that tab's menu
    //     item does (_ClaudeSessionForTab, then _ShowTranscriptOverlayForSession: a Claude transcript or a
    //     Codex rollout, at the level last picked, one dispatcher tick later). Anywhere else — a shell tab, a
    //     claude not yet bound to its tab, the Agent Manager page (no tab is focused there) — the action is
    //     NOT handled, so the key goes on to what has the keyboard: a shell keeps its own F4 (cmd.exe asks
    //     for a character to delete up to), and on the page a focused ComboBox opens its list.
    //   * the view is open — close it, whatever conversation it shows (a menu may have opened it on another
    //     session) and wherever it was opened from; the keyboard goes back to the focused tab
    //     (_FocusCurrentTab, the overlay's closed handler). Closing on the key-DOWN is safe here, unlike Esc
    //     or Enter: F4 makes no character, so nothing of the keystroke follows the keyboard into claude.
    //     While the view is up every key lands in its card, so the key reaches this action only through the
    //     window's tunneling handler (TerminalPage.cpp's _ManagerPaneNavPreviewKeyDown), which also swallows
    //     a held key's repeats on both sides of the toggle (_transcriptKeyRepeatLatchVk).
    // The command palette runs it too: its "Show session transcript" entry acts the same way.
    // Parameters:
    //   sender — unused (the action dispatcher's sender; the focused tab is read from the page).
    //   args   — the action's event args: Handled(true) when the view was opened or closed, Handled(false)
    //            when the key must pass through (see above).
    // Throws nothing of its own: the work is contained — a failure is an [exc] line (Rule #18), and the key
    // then passes through unless the view was already asked to open or close — and what is left outside the
    // try is the plain Handled write on the dispatcher's own args, as in every action handler.
    void TerminalPage::_HandleAgentShowSessionTranscript(const winrt::Windows::Foundation::IInspectable& /*sender*/,
                                                         const winrt::Microsoft::Terminal::Settings::Model::ActionEventArgs& args)
    {
        bool handled = false;
        try
        {
            if (_TranscriptOverlayIsOpen())
            {
                // The reason names the action, not the key: the user may have bound it to another key, or run it from
                // the palette. hooks.log: "[nav] transcript-close <sid8> (agentShowSessionTranscript)".
                _CloseTranscriptOverlay(L"agentShowSessionTranscript"); // noexcept
                handled = true;
            }
            else if (!_managerPageVisible)
            {
                if (const auto tab = _GetFocusedTab())
                {
                    // The tab menu's own resolution (TerminalPage.cpp, ShowTranscriptRequested): the session this
                    // window hosts in that tab, Claude or Codex — "" for a shell tab, which keeps the key.
                    if (const auto sid = _ClaudeSessionForTab(tab); !sid.empty())
                    {
                        // Never throws; logs "[nav] transcript-show <sid8> (from agentShowSessionTranscript)" when it opens.
                        _ShowTranscriptOverlayForSession(sid, L"agentShowSessionTranscript");
                        handled = true;
                    }
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: `handled` says whether the view was already asked to open or close; when it was not,
            // the key passes through as it would on a shell tab.
            ::Agentmaster::AgentLogCaughtException(L"_HandleAgentShowSessionTranscript");
        }
        args.Handled(handled);
    }
}
