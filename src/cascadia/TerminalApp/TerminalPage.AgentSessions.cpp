// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster TerminalPage implementation (7 partial files)
// The TerminalPage-side Agentmaster glue -- engine wiring + session lifecycle + observer +
// window-record + the Sessions browser -- connecting the Manager engine to WT's TerminalPage.
// Same class (TerminalPage, declared in TerminalPage.h), split across same-class partial TUs (the
// upstream TabManagement.cpp pattern) so TerminalPage.cpp stays close to upstream.
//
// Partial files in this group (★ marks THIS file):
//   TerminalPage.AgentEngine.cpp               - ~TerminalPage, _InitAgentmasterEngine (consume the process-wide SharedEngine), the Agent Manager page (+ its Home button), _WireAgentManagerContent
// ★ TerminalPage.AgentSessions.cpp             - spawn/launch/restore/close/adopt for Claude + Codex; tab-title sync; smart naming + per-dir tab color
//   TerminalPage.AgentObserver.cpp             - the per-tab overlay/badge bind/reconcile/liveness (incl. managed-Codex) + the Fleet Observer UI lane (_ObserverProbe)
//   TerminalPage.AgentWindowRecord.cpp         - M10 per-window record capture/flush/restore + reopen saved windows (Claude + Codex tab refs)
//   TerminalPage.AgentSessionsPage.cpp         - the Sessions browser (SESSIONS.md): shell + list (search / _RenderSessionsTable / detail + off-thread summary)
//   TerminalPage.AgentSessionsPageActions.cpp  - the Sessions browser row actions: resume/fork, selection nav, hide/unhide/reset, favorite, rename, row filter, overlay registry
//   TerminalPage.AgentSessionsPage.Internal.h  - the Sessions-browser Sess* file-local helpers shared by the two SessionsPage TUs above (anonymous namespace)
// ======================================================================================
//
// Agentmaster — Claude session lifecycle on this window (M8 lifecycle + Rules #6/#11/#12):
// spawn/launch (ConPTY wired for hooks), the process-once fleet load (startup ARCHIVES,
// never auto-launches), the archive seams (tab-X / no-tab / window-teardown), restore
// (claude --resume, transcript-gated), adopt-external (resume a foreign claude's
// conversation), session<->tab/connection reverse lookups, cross-window move eviction,
// and the one-title / one-color-per-directory identity sync.
//
// This file implements TerminalPage methods (same class, separate TU — the
// TabManagement.cpp pattern) so the Agentmaster additions live in responsibility-
// grouped files and TerminalPage.cpp stays close to upstream (cheap rebases).

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/utils.hpp" // GuidToPlainString (WT_SESSION match)

#include "AgentCatchLog.h" // AgentLogCaughtException — full-detail swallowed-exception forensics (type/hr/msg + throw stacks)
#include "AgentAutomation.h" // AgentStateWord — the tab item's accessible state word (_SetTabAgentDot, E2E_TESTING.md §6.3)
#include "AgentStatusColors.h" // AgentStatusColorFor — the shared state->color palette (tab dot)
#include "AgentTabOverlay.h" // _claudeOverlays.erase needs the complete com_ptr<AgentTabOverlay> type
#include "AgentModelPrompt.h" // AgentBuildSpecifyModelCard — the shared "Specify a model..." prompt this page hosts
#include "AgentPanelFocus.h" // Agentmaster (TCM-K2): where the keyboard goes back to when the "Specify a model" prompt closes
#include "AgentMaster/AiSessionTitle.h" // AiTitleWantedAtLaunch — a new session's AI-title mark (AI_TITLES.md)
#include "AgentMaster/ApiErrorRewind.h" // the API-ERROR REWIND before a resume (HOOKS.md "API-error turns")
#include "AgentMaster/ClaudeSpawn.h" // BuildClaudeSpawn / ClaudeConversationExists / AppendStateLog
#include "AgentMaster/CommandWatch.h" // IsSaneWatchPath — the /handover action's path re-assert (COMMANDS.md)
#include "AgentMaster/Engine.h" // SharedEngine (AM_SESSION stamp; restoreMutex barrier)
#include "AgentMaster/HooksBridge.h" // PipeName for the spawn spec
#include "AgentMaster/LaunchPresetsOs.h" // PRESETS (HARNESSES.md): launch-target snapshot (launchArgs) + compile + the key read
#include "AgentMaster/LowRamPark.h" // JudgeLowRamPark & co. - which tab the low-RAM park may take (AGENT_MANAGER.md "The low-RAM park")
#include "AgentMaster/FleetDb.h" // PersistFleetNow / FleetBulkScope — the fleet store's critical commits and the restore's one batch (SESSIONS_STORE.md §4.4)
#include "AgentMaster/Persistence.h" // DeriveSessionTitle / LoadSessionsForStartup / LoadAppSettings / dir colors
#include "AgentMaster/ProcessInspect.h" // ProcessAlive / ProcessStartUnixMs / ResolveSessionId
#include "AgentMaster/ProcessObserver.h" // External() — an Adopt takes the external's CURRENT (presence-resolved) conversation id
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/SessionStore.h" // SetSessionFavorite (FAVORITES.md: "Favorite & Close" dialog branch)
#include "AgentMaster/SessionTitler.h" // RequestAiRetitle / AiRetitlesInProgress — Rename Automatically and the title's pulse (AI_TITLES.md §13)
#include "AgentMaster/TabCloseSuccessor.h" // PickCloseSuccessorIndex — a close never wakes a dormant tab (FAVORITES.md §4a)

using namespace winrt;
using namespace winrt::Microsoft::Management::Deployment;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::Settings::Model;
using namespace winrt::Microsoft::Terminal::TerminalConnection;
using namespace winrt::Microsoft::Terminal;
using namespace winrt::Windows::ApplicationModel::DataTransfer;
using namespace winrt::Windows::Foundation::Collections;
using namespace winrt::Windows::System;
using namespace winrt::Windows::UI;
using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::UI::Text;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace ::TerminalApp;
using namespace ::Microsoft::Console;
using namespace ::Microsoft::Terminal::Core;
using namespace std::chrono_literals;

namespace winrt
{
    namespace MUX = Microsoft::UI::Xaml;
    namespace WUX = Windows::UI::Xaml;
    using IInspectable = Windows::Foundation::IInspectable;
    using VirtualKeyModifiers = Windows::System::VirtualKeyModifiers;
}

namespace winrt::TerminalApp::implementation
{
    // Agentmaster: per-directory tab color helpers — the engine persists colors as "#RRGGBB"
    // strings; these convert to/from the WT tab color (alpha forced opaque).
    static std::wstring ClaudeColorToHex(const winrt::Windows::UI::Color& c)
    {
        wchar_t buf[8];
        ::swprintf(buf, 8, L"#%02X%02X%02X", static_cast<unsigned>(c.R), static_cast<unsigned>(c.G), static_cast<unsigned>(c.B));
        return buf;
    }
    static std::optional<winrt::Windows::UI::Color> ClaudeHexToColor(const std::wstring& hexIn)
    {
        std::wstring s = hexIn;
        if (!s.empty() && s.front() == L'#')
        {
            s.erase(0, 1);
        }
        if (s.size() != 6)
        {
            return std::nullopt;
        }
        const auto byteAt = [&s](size_t i) {
            return static_cast<uint8_t>(::wcstoul(s.substr(i, 2).c_str(), nullptr, 16));
        };
        winrt::Windows::UI::Color c{};
        c.A = 255;
        c.R = byteAt(0);
        c.G = byteAt(2);
        c.B = byteAt(4);
        return c;
    }

    // Agentmaster (new-session sort placement): the wall-clock "now" a NEW session's activity anchor is
    // stamped with at creation (_LaunchClaudeSession / _LaunchCodexSession — see the stamp sites for why).
    // It MUST be the clock every other SessionInfo timestamp uses — Unix-epoch MILLISECONDS from the
    // system clock: the hook wire `ts` the registry compares against (OnHookEvent's monotonic max), the
    // engine TUs' NowMs, and the persisted sessions.json values. A steady_clock reading would be in a
    // different epoch, so the max-compare against a later hook would silently keep the wrong value and
    // the persisted number would be meaningless after a restart.
    // Returns: milliseconds since 1970-01-01 UTC. Never throws (system_clock::now is noexcept and the
    //   duration arithmetic cannot fail).
    static int64_t SessionCreationNowUnixMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // Agentmaster (native-exe-only policy): surface the "Claude Code (native) not found" notice from a
    // FULL-WINDOW page (Archive / Sessions) or a tab/CLI entry point, where the Manager page's rich
    // install modal (_ShowClaudeMissing) can't render. The decision is still the synchronous
    // EnsureClaudeAvailable() gate at each launch choke point; this is only the user-facing prompt shown
    // when that returns false. Idempotent: _claudeMissingPromptShowing collapses a burst — e.g. a bulk
    // Restore that calls the gate once per checked Claude session — to ONE dialog. Buttons-only (XAML-
    // Islands-safe) + agentmaster-dark, matching the pages' other dialogs. "Get Claude Code" opens the
    // setup docs; "OK" dismisses. There is no Re-check button by design — EnsureClaudeAvailable()
    // re-resolves on the NEXT attempt, so once `claude install` finishes the prompt simply stops
    // appearing and the action proceeds.
    winrt::fire_and_forget TerminalPage::_PromptClaudeMissing()
    {
        // MESSAGING.md §21.23: a launch the Telegram bot asked for has nobody at the PC to read this — record the refusal for
        // its answer (_RemoteLaunch) and show nothing. Runs synchronously inside the launch (before any co_await), which is the
        // only time the latch is set.
        if (_NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::ClaudeMissing, {}))
        {
            co_return;
        }
        if (_claudeMissingPromptShowing)
        {
            co_return; // a prompt is already up (or queued this tick) — never stack duplicates
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // no presenter to show with — the gate already aborted the launch, so just bail
        }
        _claudeMissingPromptShowing = true; // set BEFORE the first co_await so a synchronous bulk loop dedupes

        // Agentmaster (terminate-net): an exception escaping this fire_and_forget (a teardown-race
        // ShowDialog throw, XAML failing the dialog build) would std::terminate the app over an
        // informational prompt. Contain it — and RE-ARM the dedupe flag in the catch, else a failed
        // dialog would leave _claudeMissingPromptShowing stuck true and the not-found prompt could
        // never show again for the window's lifetime.
        const auto weak = get_weak();
        try
        {
        // Which one-click fix applies (npm-legacy => migrate via `claude install`; nothing => the official
        // claude.ai native bootstrap). Computed before the dialog so the Primary button is labeled for it.
        const auto installKind = ::Agentmaster::ClaudeInstallKind();
        const wchar_t* const installText = (installKind == ::Agentmaster::ClaudeInstallState::LegacyNpm) ?
                                               L"Run claude install" :
                                               L"Install native (PowerShell)";

        ContentDialog dialog;
        dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
        dialog.Title(winrt::box_value(L"Claude Code (native) not found"));
        dialog.Content(winrt::box_value(winrt::hstring{
            L"Agentmaster drives the native claude.exe, and none was found on PATH, in "
            L"%USERPROFILE%\\.local\\bin, or behind an npm claude.cmd. Launching, resuming, forking, and "
            L"adopting Claude sessions stay disabled until one is available \x2014 a pure-Node `claude` is "
            L"not supported.\n\nUse the button below to install it in a PowerShell window (or run  claude "
            L"install  yourself), then try again \x2014 Agentmaster re-checks automatically, so this notice "
            L"stops appearing once it's found. You can also point at an existing claude.exe in "
            L"Settings \x2192 Claude binary." }));
        dialog.PrimaryButtonText(installText); // the one-click install/migrate
        dialog.SecondaryButtonText(L"Get Claude Code"); // opens the setup docs
        dialog.CloseButtonText(L"OK");
        dialog.DefaultButton(ContentDialogButton::Close); // Enter/Esc = dismiss (never auto-launch an installer)

        const auto result = co_await presenter.ShowDialog(dialog);
        const auto strong = weak.get(); // ShowDialog awaits; re-acquire before touching state
        if (!strong)
        {
            co_return; // window torn down while the dialog was up — the flag dies with the object
        }
        strong->_claudeMissingPromptShowing = false; // dialog dismissed — re-arm for the next not-found gate
        if (result == ContentDialogResult::Primary)
        {
            ::Agentmaster::LaunchClaudeInstall(installKind); // open a visible PowerShell window running the install/migrate command
        }
        else if (result == ContentDialogResult::Secondary)
        {
            try
            {
                winrt::Windows::System::Launcher::LaunchUriAsync(winrt::Windows::Foundation::Uri{ L"https://code.claude.com/docs/en/setup" });
            }
            CATCH_LOG();
        }
        }
        catch (...)
        {
            if (const auto strong = weak.get())
            {
                strong->_claudeMissingPromptShowing = false; // re-arm (see the note above)
            }
            ::Agentmaster::AgentLogCaughtException(L"_PromptClaudeMissing");
        }
    }

    // Agentmaster (PRESETS, HARNESSES.md §6.4): the "this preset can't launch" notice. Modeled on
    // _PromptClaudeMissing: buttons-only (a text box inside a ContentDialog gets no keypresses under XAML
    // Islands — and this dialog needs none), agentmaster-dark, deduped across a burst. The refusal already
    // happened at the launch seam; this only explains it.
    winrt::fire_and_forget TerminalPage::_PromptPresetLaunchError(std::wstring message)
    {
        // MESSAGING.md §21.23: a launch the Telegram bot asked for — the preset's refusal goes back to the phone in the launch's
        // answer (_RemoteLaunch), with the preset's own words, and no dialog waits on the PC for someone who may not be there.
        if (_NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::PresetRefused, message))
        {
            co_return;
        }
        // HOOKS.md "Connection lost mid-response — the automatic restart": a restart this window made by itself (a session
        // whose connection was lost) shows no dialog either — nobody asked for it, and the user may not be at the PC. The
        // refusal is recorded for _RestartAfterConnectionLost, which logs it and leaves the session in Error for the user.
        // Read before the first co_await, so it runs inside the synchronous restart that set the flag.
        if (_connectionLostRestartInFlight)
        {
            try
            {
                if (_connectionLostRestartRefusal.empty())
                {
                    _connectionLostRestartRefusal = message;
                }
            }
            catch (...)
            {
                // Rule #18 (and the fire_and_forget terminate-net). Recovery: the dialog stays suppressed; the automatic restart
                // still sees that nothing was swapped in (its connection check) and logs the refusal without these words.
                ::Agentmaster::AgentLogCaughtException(L"_PromptPresetLaunchError (automatic restart)");
            }
            co_return;
        }
        if (_presetLaunchErrorShowing)
        {
            co_return; // one notice at a time: a window restore of N keyless preset sessions shows ONE
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // nowhere to show it — the [launch-blocked] log line still records the refusal
        }
        _presetLaunchErrorShowing = true; // set BEFORE the first co_await so a synchronous burst dedupes
        const auto weak = get_weak();
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate (the whole process, every
        // window). Contain it, and re-arm the dedupe flag in the catch, or the notice is dead for this window.
        try
        {
            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(L"This preset can't start"));
            dialog.Content(winrt::box_value(winrt::hstring{ message + L"\n\nNothing was started: a preset session never falls back to your Claude login, because that would run another model on another account." }));
            dialog.CloseButtonText(L"OK");
            dialog.DefaultButton(ContentDialogButton::Close);
            co_await presenter.ShowDialog(dialog);
            if (const auto strong = weak.get())
            {
                strong->_presetLaunchErrorShowing = false;
            }
        }
        catch (...)
        {
            if (const auto strong = weak.get())
            {
                strong->_presetLaunchErrorShowing = false;
            }
            ::Agentmaster::AgentLogCaughtException(L"_PromptPresetLaunchError");
        }
    }

    // Agentmaster (PRESETS, HARNESSES.md §8.2): the "Add presets" help, shown by the "Add presets…" item every model
    // menu this page serves carries while the user has no preset at all. Modeled on _PromptPresetLaunchError:
    // buttons-only, agentmaster-dark, one OK (the user's request: a dialog that says where presets are added).
    winrt::fire_and_forget TerminalPage::_PromptAddPresets()
    {
        if (_addPresetsHelpShowing)
        {
            co_return; // already up: one dialog, however many clicks
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // nowhere to show it (a window still starting): the click does nothing, and launches nothing
        }
        _addPresetsHelpShowing = true; // set BEFORE the first co_await so a second click in the same tick dedupes
        const auto weak = get_weak();
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate (the whole process, every window).
        // Contain it, and re-arm the dedupe flag in the catch, or the help could never show again for this window.
        try
        {
            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(winrt::hstring{ ::Agentmaster::kAddPresetsHelpTitle }));
            // Every surface this page serves (the tab menu, the Sessions page, the side panel's launcher) is outside the
            // Agent Manager, so the text starts with how to open it.
            dialog.Content(winrt::box_value(winrt::hstring{ ::Agentmaster::AddPresetsHelpText(/*inAgentManager*/ false) }));
            dialog.CloseButtonText(L"OK");
            dialog.DefaultButton(ContentDialogButton::Close);
            co_await presenter.ShowDialog(dialog);
            if (const auto strong = weak.get())
            {
                strong->_addPresetsHelpShowing = false;
            }
        }
        catch (...)
        {
            if (const auto strong = weak.get())
            {
                strong->_addPresetsHelpShowing = false;
            }
            ::Agentmaster::AgentLogCaughtException(L"_PromptAddPresets");
        }
    }

    // Agentmaster (PENDING_INPUT.md §8f): see the header. Modeled on _PromptAddPresets, with a second button: Cancel is the
    // default and Esc's answer, because it is the one that loses nothing (the draft stays in the input box).
    winrt::fire_and_forget TerminalPage::_AskQueueWithoutPaste(std::wstring sessionId, std::wstring placeholder, std::function<void()> queueAnyway)
    {
        if (_queueWithoutPasteAsking)
        {
            co_return; // already asking: a double click on the mail button is one question
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return; // nowhere to ask (a window still starting): nothing is queued, the draft stays in the box
        }
        _queueWithoutPasteAsking = true; // set BEFORE the first co_await so a second click in the same tick dedupes
        const auto weak = get_weak();
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate (the whole process, every window).
        // Contain it, and re-arm the dedupe flag in the catch, or the mail button could never ask again in this window.
        try
        {
            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(winrt::hstring{ ::Agentmaster::kQueueWithoutPasteTitle }));
            dialog.Content(winrt::box_value(winrt::hstring{ ::Agentmaster::QueueWithoutPasteText(placeholder) }));
            dialog.PrimaryButtonText(::Agentmaster::kQueueWithoutPasteButton);
            dialog.CloseButtonText(L"Cancel");
            dialog.DefaultButton(ContentDialogButton::Close);
            const auto result = co_await presenter.ShowDialog(dialog);
            const auto strong = weak.get();
            if (!strong)
            {
                co_return; // the window closed under the question: no session of it is left to queue into from here
            }
            strong->_queueWithoutPasteAsking = false;
            const bool anyway = result == ContentDialogResult::Primary;
            ::Agentmaster::LogNav(L"queue-without-paste " + ::Agentmaster::ShortId(sessionId) + L" " + placeholder + (anyway ? L" -> queued anyway" : L" -> cancelled (the draft stays in the box)"));
            if (anyway && queueAnyway)
            {
                queueAnyway();
            }
        }
        catch (...)
        {
            if (const auto strong = weak.get())
            {
                strong->_queueWithoutPasteAsking = false;
            }
            ::Agentmaster::AgentLogCaughtException(L"_AskQueueWithoutPaste");
        }
    }

    std::optional<::Agentmaster::LaunchArgs> TerminalPage::_StoredLaunchArgsFollowingChain(const std::wstring& sessionId)
    {
        std::wstring cur = sessionId;
        for (int hop = 0; hop < 8 && !cur.empty(); ++hop)
        {
            if (auto args = ::Agentmaster::LoadStoredLaunchArgs(cur))
            {
                return args;
            }
            if (!_sessionRegistry)
            {
                break;
            }
            // Only a /clear link: the successor runs in the SAME claude process, so it IS on the predecessor's
            // preset. A /handover successor stored its own snapshot at birth (or deliberately has none).
            const auto info = _sessionRegistry->GetWithoutQueue(cur);
            if (!info || info->continuedVia != L"clear" || info->continuedFromId.empty() || info->continuedFromId == cur)
            {
                break;
            }
            cur = info->continuedFromId;
        }
        return std::nullopt;
    }

    bool TerminalPage::_ResolveLaunchForSpawn(const std::wstring& token, const std::wstring& inheritFromId, const std::wstring& dir, const ::Agentmaster::AppSettings& settings, std::optional<::Agentmaster::LaunchArgs>& args, std::optional<::Agentmaster::CompiledClaudeLaunch>& compiled, std::wstring& error)
    {
        args.reset();
        compiled.reset();
        error.clear();
        if (!token.empty())
        {
            // A menu pick: a NEW snapshot (tiers 1-2 frozen now). A deleted preset refuses rather than
            // silently launching on Default.
            args = ::Agentmaster::LaunchArgsForTarget(token, settings, dir, error);
            if (!args)
            {
                return error.empty(); // "" token text (all blanks) = no pick; a failed preset pick = refuse
            }
        }
        else if (!inheritFromId.empty())
        {
            args = _StoredLaunchArgsFollowingChain(inheritFromId); // the session's own preset/model, again
        }
        if (!args)
        {
            return true; // Default: the plain spawn, byte-identical to before presets existed
        }
        ::Agentmaster::CompiledClaudeLaunch c;
        if (!::Agentmaster::CompileLaunchForSpawn(*args, settings, dir, c, error))
        {
            return false;
        }
        compiled = std::move(c);
        return true;
    }

    // Agentmaster: launch a fresh Claude session (the Manager's "Launch Claude"). insertPosition
    // threads tab placement: -1 (the default) keeps the end/NewTabPosition behavior; a tab
    // context-menu "New Session Here" passes clickedIndex+1 so the new tab lands next to it.
    // presetSessionId (MESSAGING.md §21.17): the id the session takes when the caller chose one — the
    // Telegram bot's new-thread picker mints it so the user's thread is bound to the session before the
    // tab exists; "" mints one here, as every other launch does.
    // Returns the new session's id, or "" when no tab opened (the claude.exe gate, a refused preset, a
    // failed pane): the Telegram bot's launch answers with it (MESSAGING.md §21.23, _RemoteLaunch); the
    // other callers ignore it.
    // opening (AI_TITLES.md §14): what the new-session card gave — its title wins over `title`, and its first message
    // goes with the launch, or through the session's queue when the command line cannot carry it.
    std::wstring TerminalPage::_SpawnClaudeSession(winrt::hstring workingDir, winrt::hstring title, uint32_t insertPosition, winrt::hstring model, const std::wstring& presetSessionId, const ::Agentmaster::SessionOpening& opening)
    {
        // Nav audit: the user asked for a FRESH session here (Manager "Launch Claude", a tree/board/
        // Sessions-page "Open New Session Here", or a tab-menu spawn). The resulting minted id lands
        // in the downstream [spawn] line. A launch-model pick rides the line (model=<id>) so "which
        // model did that session start on" reads straight off the journey.
        ::Agentmaster::LogNav(L"open-new claude dir=" + std::wstring{ workingDir } + (model.empty() ? std::wstring{} : (L" model=" + std::wstring{ model })) + (_openClaudeTabInBackground ? L" [bg]" : L""));
        // Agentmaster (FOLDER_GATE.md — THE MISSING-FOLDER GATE): a new session in a folder that is gone only fails. Nothing of it
        // exists yet, so "Choose the folder…" moves nothing: the session opens in the folder picked.
        if (!_FolderGatePasses({}, std::wstring{ workingDir }, L"a new session", [weak = get_weak(), workingDir, title, insertPosition, model, presetSessionId, opening](std::wstring newFolder) {
                if (const auto self = weak.get())
                {
                    self->_SpawnClaudeSession(newFolder.empty() ? workingDir : winrt::hstring{ newFolder }, title, insertPosition, model, presetSessionId, opening);
                }
            }))
        {
            ::Agentmaster::LogNav(L"open-new claude done (held \x2014 a question decides: its folder is missing, or PowerShell 7 is)"); // pairs the BEGIN
            return {};
        }
        // Native-exe-only policy gate (auto-recovering). A page / tab-menu spawn that reaches here did
        // NOT pass through the Manager's rich modal, so prompt with the page dialog instead of silently
        // no-op'ing at _LaunchClaudeSession's backstop. (A Manager-tab spawn already gated upstream and
        // only reaches here when Claude IS present — a cache hit.)
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            ::Agentmaster::LogNav(L"open-new claude done (blocked \x2014 no native claude.exe; install prompt shown)"); // pair the BEGIN so an unpaired begin always means a crash, never the gate
            _PromptClaudeMissing(); // a remote launch records the refusal instead of the dialog (MESSAGING.md §21.23)
            _FinishSessionOpening({}, opening, false, {}); // noexcept: what was typed in the card waits there for the next open
            return {};
        }
        const std::wstring launchPrompt = _OpeningLaunchPrompt(opening);
        const auto spawnedTab = _LaunchClaudeSession(workingDir, opening.title.empty() ? title : winrt::hstring{ opening.title }, std::nullopt, {}, insertPosition, std::wstring{ model }, launchPrompt, {}, presetSessionId, {}, opening.mark);
        // Nav audit END (pairs with the open-new BEGIN above): the minted id of the fresh session. An
        // open-new with no matching done = the launch crashed/no-op'd before the tab was created.
        const std::wstring spawnedId = spawnedTab ? _ClaudeSessionForTab(spawnedTab) : std::wstring{};
        _FinishSessionOpening(spawnedId, opening, !launchPrompt.empty(), {}); // noexcept; a no-op for a launch without a dialog
        ::Agentmaster::LogNav(L"open-new claude done " + (spawnedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(spawnedId))));
        return spawnedId;
    }

    // Agentmaster (COMMANDS.md — the /handover family): a CommandWatch markdown await resolved —
    // the origin session ran `/handover <context-or-filepath>` (inPlace=false), its in-place twin
    // `/handover-here <context-or-filepath>` (inPlace=true), or the fill-not-send member
    // `/handover-standby <context-or-filepath>` (standby=true — §5b), and the handover markdown it
    // was instructed to Write now exists on disk. Every window's command-action sink lands here (UI
    // thread, via the engine fan-out); ONLY the window hosting the origin session's tab acts.
    // COMMON to all three commands: same effective working dir (the "Open New Session Here"
    // semantics), "<origin title> (handover)"-chained titles, and FAN-OUT delivery — EACH collected
    // HANDOVER-*.md starts its OWN successor session whose FIRST USER MESSAGE is that file's
    // CONTENT, VERBATIM and IN FULL (the per-file delivery tiers below — commandline positional
    // prompt / bracketed-paste stdin / pointer fallback): one command writing N files hands off to
    // N parallel successors, in write order. They differ in where the FIRST successor lives and
    // whether the message is SENT: /handover spawns every successor as a NEW tab right of the
    // origin; /handover-here's first file REPLACES the origin tab in place
    // (_RestartTabIntoFreshSession — the Restart-session swap into a fresh "New Session Here ->
    // Default" conversation; the origin is archived, resumable from the Sessions browser) with any
    // additional files' successors beside it, DEGRADING to the new-tab spawn when the in-place
    // swap is unavailable so the handover itself is never lost; /handover-standby spawns new tabs
    // like /handover but SUBMITS NOTHING — every file (content and pointer alike) is handed to the
    // pump's STANDBY lane, which TYPES it into the successor's input box (BuildPromptFill, the
    // bracketed paste minus the submit CR) so the briefing sits one Enter away until the user
    // sends it. The commandline tier is structurally excluded under standby (a positional prompt
    // auto-submits at launch — the exact thing standby exists to prevent). Repeatable by design —
    // every family command in a conversation creates its own successor(s).
    void TerminalPage::_HandleCommandHandover(const std::wstring& sessionId, const std::wstring& mdPayload, const std::wstring& commandArgs, bool inPlace, bool standby)
    try
    {
        const auto tabIt = _claudeTabs.find(sessionId);
        if (tabIt == _claudeTabs.end())
        {
            return; // not our window (the fan-out reaches every window; the single host acts)
        }
        if (!_sessionRegistry)
        {
            return;
        }
        // The payload is the fired await's PATH SET — one command may have written SEVERAL
        // HANDOVER-*.md files, '|'-joined by the engine binding (JoinWatchPaths; '|' is illegal
        // in a real Windows path and rejected per-path at the match, so the split is unambiguous).
        //
        // Safeguard belts, re-asserted per path. The watch already vetted each (IsSaneWatchPath
        // at match) and their presence (the fire gate) — re-assert BOTH here: a path feeds a log
        // line + the successor's launch prompt (a control char / quote would corrupt either), and
        // a file can vanish in the fire -> UI-hop window. A vanished/insane SUBSET is dropped
        // (logged) and the handover proceeds with the survivors; ALL gone -> drop entirely (a
        // successor pointed at nothing is worse than none — the user re-runs the command).
        std::vector<std::wstring> mdPaths;
        for (const auto& p : ::Agentmaster::SplitWatchPaths(mdPayload))
        {
            if (!::Agentmaster::IsSaneWatchPath(p))
            {
                continue; // never log an insane path
            }
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (!::GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fad) ||
                (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
                (fad.nFileSizeLow == 0 && fad.nFileSizeHigh == 0))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(sessionId) + L" md vanished before spawn: " + p + L" (dropped from the set)\n");
                continue;
            }
            mdPaths.push_back(p);
        }
        if (mdPaths.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(sessionId) + L" every md vanished/insane before spawn (dropped)\n");
            return;
        }
        const auto s = _sessionRegistry->Get(sessionId);
        if (!s || !s->live)
        {
            return; // archived/vanished between fire and hop — nothing to hand over to
        }
        const std::wstring navTag = standby ? L"handover-standby" : (inPlace ? L"handover-here" : L"handover"); // the [nav] begin/end pair stays per-command
        ::Agentmaster::LogNav(navTag + L"-begin " + ::Agentmaster::ShortId(sessionId) + L" md=" + ::Agentmaster::JoinWatchPaths(mdPaths));

        // The successor spawns where the origin WORKS (EffectiveWorkingDir — the same dir every
        // "Open New Session Here" uses), falling back to the launch cwd inside that resolver.
        const std::wstring dir = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *s);

        // "<origin title> (handover)", bumped past titles the registry already holds (live OR
        // archived — the Sessions browser lists both, and two rows named identically would be
        // ambiguous). DeriveSuffixedTitle bumps its own trailing group, so re-deriving from the
        // last candidate walks (handover) -> (handover 2) -> (handover 3) …; the cap is a
        // pathological-registry guard, not a real limit.
        // FAN-OUT delivery (COMMANDS.md §5): EACH collected HANDOVER-*.md starts its OWN
        // successor — one typed /handover writing N files hands off to N parallel successor
        // sessions, in write order, each file becoming ITS successor's first user message.
        // (The original join-into-one-successor semantics is superseded by design: "two
        // HANDOVER-*.md files start TWO tabs, one for message a and one for message b".)
        // Per file:
        //   * title — "<origin title> (handover)", bumped past titles the registry already holds
        //     (live OR archived — two identical rows in the Sessions browser would be ambiguous;
        //     DeriveSuffixedTitle bumps its own trailing group). Each successor REGISTERS before
        //     the next file's title derives (a fresh per-file snapshot), so a fan-out chains
        //     (handover) -> (handover 2) -> (handover 3) naturally; the cap is a
        //     pathological-registry guard, not a real limit;
        //   * placement — sequential slots right of the origin tab, so write order reads
        //     left-to-right on the strip. /handover-here's FIRST file REPLACES the origin tab in
        //     place instead (_RestartTabIntoFreshSession; a refused/failed swap DEGRADES to the
        //     new-tab spawn — losing the in-place nicety beats losing the handover), and each
        //     ADDITIONAL file opens its own tab beside it;
        //   * delivery — the file's CONTENT, VERBATIM and IN FULL, NEVER truncated, through the
        //     per-file tiers: fits the escape-aware commandline threshold (PsEscapedCost <=
        //     kHandoverPromptEscapedBudget) -> the launch commandline's positional prompt (the
        //     zero-race channel; both CreateProcessW hops cap at 32,767 chars, hence the tier);
        //     over it -> parked as a Pending prompt on THAT successor's queue and injected as ONE
        //     bracketed paste by _PumpHandoverInjections once its session starts (the ConPTY
        //     stdin has no size ceiling); unreadable/whitespace-only/beyond-sanity-cap -> that
        //     successor gets the pointer-style prompt naming its file, so its handover still
        //     functions and nothing was silently cut.
        uint32_t nextInsert = static_cast<uint32_t>(-1); // -1 == end/NewTabPosition default
        if (const auto originTab = tabIt->second.get())
        {
            nextInsert = originTab.TabViewIndex() + 1;
        }
        // §6b successor shaping (read from the live _appSettings — Save/broadcast keep it fresh,
        // so these apply to the NEXT handover with no restart):
        //   * model — the PER-COMMAND successor model ("" == Default, the settings model); every
        //     file of one command's fan-out launches with its command's pick. A per-MESSAGE hint
        //     in the typed command's leading words ("/handover [fable] …") overrides it for THIS
        //     handover alone (resolved just below);
        //   * title — a per-MESSAGE bracketed title in the typed command outranks the family
        //     find/replace rewrite candidate (pure, guarded — "" when unset / invalid / no-match /
        //     blank result), which outranks the classic "(handover)" naming; whichever wins, the
        //     uniqueness bump below applies;
        //   * delete-after — remove a HANDOVER md once its successor exists and the delivery is
        //     SECURED (content tier: the document rides the launch commandline; paste tier: parked
        //     durably at the front of the successor's queue). The POINTER tier never deletes (the
        //     successor must read the file), and a failed spawn leaves its file untouched.
        std::wstring successorModel = standby ? _appSettings.commandHandoverStandbySuccessorModel :
                                      inPlace ? _appSettings.commandHandoverHereSuccessorModel :
                                                _appSettings.commandHandoverSuccessorModel;
        // §6b per-MESSAGE hints: the typed command's leading words may name a model and/or pin an
        // explicit successor TITLE — "/handover [fable] do a b c", "/handover fable 5: fix x",
        // "/handover [fable] [my title] do x", "/handover-standby [my title] fix x" (a first
        // bracket matching NO model FALLS BACK to the title slot). The model is matched
        // partially/caselessly (characters-only) against BOTH sides of every launchModels entry
        // (display name + id, ParseHandoverArgsHints); a hit overrides the per-command combo for
        // THIS handover alone (every file of the fan-out — one command, one pick). The bracketed
        // title is VERBATIM and outranks the find/replace rewrite AND the classic "(handover)"
        // naming (the per-file uniqueness bump below still applies, so a fan-out's later files
        // walk "<title> (handover)" / "(handover 2)" …). No hit changes nothing, and the hint
        // text itself stays in the origin's context verbatim (nothing is stripped anywhere).
        // PRESETS: the spec gains the visible presets ("Name | @id"), so "/handover [mimo] ..." can pick one.
        const auto argsHints = ::Agentmaster::ParseHandoverArgsHints(commandArgs, ::Agentmaster::LaunchMenuSpec(_appSettings.launchModels));
        if (!argsHints.modelId.empty())
        {
            successorModel = argsHints.modelId;
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(sessionId) + L" successor model from the message hint: " + argsHints.modelId + L"\n");
        }
        if (!argsHints.title.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(sessionId) + L" successor title from the message hint: " + argsHints.title + L"\n");
        }
        std::wstring doneIds; // the -done nav line's parallel per-file lists (position i == file i)
        std::wstring doneModes;
        bool inPlaceFellBack = false;
        for (size_t fileIdx = 0; fileIdx < mdPaths.size(); ++fileIdx)
        {
            const std::wstring& mdPath = mdPaths[fileIdx];
            // Per-file successor title — re-snapshot each iteration: the previous file's
            // successor is already Upserted, so the bump walks the chain instead of colliding.
            // Precedence: the per-MESSAGE bracketed title (most specific — the user typed it into
            // THIS command) > the §6b find/replace rewrite > the classic "<origin> (handover)".
            std::wstring successorTitle = argsHints.title;
            if (successorTitle.empty())
            {
                successorTitle = ::Agentmaster::DeriveHandoverSuccessorTitle(s->title, _appSettings.commandHandoverTitleFindRegex, _appSettings.commandHandoverTitleReplace);
            }
            if (successorTitle.empty())
            {
                successorTitle = ::Agentmaster::DeriveSuffixedTitle(s->title, L"handover");
            }
            {
                const auto sessions = _sessionRegistry->Snapshot();
                const auto taken = [&sessions](const std::wstring& t) {
                    for (const auto& x : sessions)
                    {
                        if (x.title == t)
                        {
                            return true;
                        }
                    }
                    return false;
                };
                for (int i = 0; i < 50 && taken(successorTitle); ++i)
                {
                    successorTitle = ::Agentmaster::DeriveSuffixedTitle(successorTitle, L"handover");
                }
            }
            const std::wstring content = ::Agentmaster::ReadHandoverDocumentPrompt(mdPath);
            // §5b: standby NEVER rides the commandline tier — claude auto-submits a positional
            // prompt at launch, the exact submit standby exists to withhold. Every standby file
            // (content and pointer alike) goes through the pump's fill lane instead.
            const bool fitsCommandline = !standby && !content.empty() && ::Agentmaster::PsEscapedCost(content) <= ::Agentmaster::kHandoverPromptEscapedBudget;
            const std::wstring pointerPrompt = L"Read the handover document at " + mdPath + L" and continue the work it describes.";
            std::wstring launchPrompt; // the commandline tier's positional prompt ("" for the paste/standby tiers)
            const wchar_t* injectMode = standby ? L"standby" : L"paste";
            if (content.empty())
            {
                injectMode = standby ? L"pointer-standby" : L"pointer";
                if (!standby)
                {
                    launchPrompt = pointerPrompt;
                }
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(sessionId) + L" md unreadable at spawn - falling back to the pointer prompt: " + mdPath + L"\n");
            }
            else if (fitsCommandline)
            {
                launchPrompt = content;
                injectMode = L"content";
            }

            std::wstring newId;
            if (inPlace && fileIdx == 0)
            {
                // /handover-here: the FIRST file's successor takes over the origin tab itself.
                if (const auto originTab = tabIt->second.get())
                {
                    newId = _RestartTabIntoFreshSession(originTab, *s, dir, successorTitle, launchPrompt, successorModel);
                }
                if (newId.empty())
                {
                    inPlaceFellBack = true;
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(sessionId) + L" in-place restart unavailable - falling back to a NEW successor tab beside the origin\n");
                }
            }
            if (newId.empty())
            {
                // PRESETS: with no successor model picked (the combo's Default, no message hint), the successor
                // inherits the ORIGIN's launch snapshot — a MiMo session hands over to MiMo, not to Opus.
                const auto successorTab = _LaunchClaudeSession(winrt::hstring{ dir }, winrt::hstring{ successorTitle }, std::nullopt, {}, nextInsert, successorModel, launchPrompt, sessionId);
                newId = successorTab ? _ClaudeSessionForTab(successorTab) : std::wstring{};
                if (!newId.empty() && nextInsert != static_cast<uint32_t>(-1))
                {
                    ++nextInsert; // the next file's tab lands right of this one (write order == strip order)
                }
            }
            // Agentmaster (the summary's conversation chain — SessionInfo::continuedFromId): record that
            // this successor CONTINUES the origin, so its summary lists the origin's conversation (up to the
            // hand-off) above its own, numbered as one conversation. No transcript carries this link — the
            // briefing reaches the successor as fresh text — so the session record is the only place it can
            // live (persisted with it). Every variant records it: a /handover-here successor that took the
            // origin's tab, each fan-out successor, a standby one. First writer wins: a successor continues
            // exactly one session, decided here, at its birth.
            if (!newId.empty())
            {
                _sessionRegistry->Update(newId, [&sessionId](::Agentmaster::SessionInfo& ss) {
                    if (ss.continuedFromId.empty())
                    {
                        ss.continuedFromId = sessionId;
                        ss.continuedVia = L"handover";
                    }
                });
            }
            if (!newId.empty() && standby)
            {
                // §5b: hand the WHOLE document (or the pointer text when unreadable) to the pump's
                // STANDBY lane — TYPED into the successor's input box once its session starts,
                // never submitted (BuildPromptFill: the bracketed paste minus the submit CR).
                // Deliberately NOT a queue row: a Pending row could be auto-SENT by a Full-mode
                // autorunner and a Sent row would arm the Enter-retry watchdog — either would
                // defeat standby, whose contract is "nothing submits without the user's Enter".
                // The mdPath rides along ONLY for the content case: the §6b delete may arm after
                // a VERIFIED fill; a pointer fill NAMES the file, so it must survive on disk.
                PendingHandoverInjection entry;
                entry.armedMs = static_cast<int64_t>(::GetTickCount64());
                entry.standbyText = content.empty() ? pointerPrompt : content;
                entry.standbyMdPath = content.empty() ? std::wstring{} : mdPath;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-standby] " + ::Agentmaster::ShortId(newId) + L" briefing armed for the FILL (chars=" + std::to_wstring(entry.standbyText.size()) + L") - typed into the input box once the session starts, never auto-submitted\n");
                _pendingHandoverInjections[newId] = std::move(entry);
            }
            else if (!newId.empty() && !content.empty() && !fitsCommandline)
            {
                // The over-budget tier: park THIS file's FULL document on ITS successor's queue
                // (Pending — the durable, visible carrier: Auto Testing lists it, Send-now can
                // deliver it manually, and a restart keeps it) and arm the pump to paste-inject
                // it once the session starts.
                ::Agentmaster::QueuedPrompt qp;
                qp.id = ::Agentmaster::NewSessionId();
                std::wstring label = content.substr(0, 56);
                std::replace(label.begin(), label.end(), L'\n', L' ');
                std::replace(label.begin(), label.end(), L'\r', L' ');
                qp.label = label;
                qp.text = content;
                qp.status = ::Agentmaster::PromptStatus::Pending;
                _sessionRegistry->Update(newId, [&](::Agentmaster::SessionInfo& ss) {
                    ss.queue.insert(ss.queue.begin(), qp); // FRONT: the handover brief precedes anything else ever queued
                });
                _pendingHandoverInjections[newId] = PendingHandoverInjection{ qp.id, static_cast<int64_t>(::GetTickCount64()), 0 };
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover] " + ::Agentmaster::ShortId(newId) + L" document over the commandline tier (escaped cost " + std::to_wstring(::Agentmaster::PsEscapedCost(content)) + L" > " + std::to_wstring(::Agentmaster::kHandoverPromptEscapedBudget) + L") - queued FULL document for paste-injection\n");
            }
            // §6b delete-after-hand-off (opt-in): ARM the deferred delete. The file stops being
            // load-bearing once its successor has actually STARTED and the delivery is SECURED —
            // content tier: the whole document is on the successor's launch commandline; paste
            // tier: parked durably at the FRONT of its queue just above (sessions.json —
            // restart-safe, Send-now-able). Deliberately NOT deleted here: a successor spawned in
            // a BACKGROUND tab starts lazily (its claude.exe only launches on first layout), and a
            // launch that never comes up must leave the briefing on disk for the user to re-run —
            // so _SweepHandoverDeletes waits for SessionInfo.started, gives up after the configured
            // commandHandoverDeleteDeadlineMinutes (default 24 h — a background tab may not be
            // visited for hours), and drops WITHOUT deleting if the session dies/archives first.
            // The POINTER tier
            // is excluded by construction (its successor's first message NAMES the file), as is a
            // failed spawn (newId empty ⇒ nothing consumed the file). STANDBY never arms HERE at
            // all — its delivery is secured only once the fill is VERIFIED in the input box, so
            // the pump's standby lane arms the delete itself on a verified fill (an undelivered
            // draft always leaves its file on disk — the file is standby's only durable copy).
            // CommandHandoverDeleteEffective, not the raw toggle: a briefing written to the session
            // SCRATCHPAD (the default) is already outside the user's repo, so the scratchpad forces
            // delete-after off regardless of the toggle (§6c) — nothing to clean up there.
            if (!newId.empty() && !standby && ::Agentmaster::CommandHandoverDeleteEffective(_appSettings) &&
                std::wstring_view{ injectMode } != L"pointer")
            {
                _pendingHandoverDeletes[newId] = PendingHandoverDelete{ mdPath, static_cast<int64_t>(::GetTickCount64()) };
            }
            if (fileIdx > 0)
            {
                doneIds += L",";
                doneModes += L",";
            }
            doneIds += newId.empty() ? std::wstring{ L"(failed)" } : ::Agentmaster::ShortId(newId);
            doneModes += injectMode;
        }
        ::Agentmaster::LogNav(navTag + L"-done new=" + doneIds + L" from=" + ::Agentmaster::ShortId(sessionId) + L" inject=" + doneModes + (inPlaceFellBack ? L" (fallback=new-tab)" : L""));
    }
    catch (...)
    {
        // Safeguard: a spawn-path failure (a torn-down tab mid-hop, a WinRT hresult, bad_alloc)
        // must never unwind the UI thread; the nav trail's unpaired handover(-here)-begin plus this
        // forensics line pinpoint the abort.
        ::Agentmaster::AgentLogCaughtException(L"_HandleCommandHandover");
    }

    // Agentmaster (COMMANDS.md — the /handover-here integration): REPLACE a managed session's live
    // pane IN PLACE with a brand-new FRESH conversation — the "Open New Session Here -> Default"
    // spawn semantics (a newly minted id, no resume/fork, no model override so the settings model
    // decides, the given working dir) delivered through the RESTART-SESSION mechanism instead of a
    // new tab. The swap recipe is _RestartManagedSession's: build the new connection (inheritCursor
    // — the origin conversation's scrollback stays readable above the successor), HardResetWithoutErase,
    // swap, Start — with deliberately NO explicit oldConn.Close() first (control.Connection() revokes
    // the output handlers and THEN closes the old connection, so the dying origin claude's teardown
    // banner lands in revoked handlers instead of printing "[process exited …]" into the successor's
    // pane). The tab bookkeeping is then ONE _BindClaudeSessionToTab call: its re-home block archives
    // the ORIGIN record (live=false + injector cleared + the [rehome]/tab-swap trail; it stays
    // resumable from the Sessions browser), re-keys _claudeTabs/_claudeOverlays onto the successor,
    // binds the successor's stdin injector to the NEW connection (Rule #3), pins the successor's own
    // title (Rule #11 — the origin's pinned text must not bleed), re-colors, re-attaches the overlay,
    // marks it started (the control is already initialized and Start() ran, so ConnectionState is
    // past NotConnected -> SetStarted(true) immediately — exactly what _PumpHandoverInjections gates
    // on), and persists the fleet. `initialPrompt` rides the fresh commandline as the positional
    // first prompt (the commandline delivery tier; the caller parks an over-budget document on the
    // successor's queue for the paste pump instead, and passes "" here). `modelOverride` (§6b —
    // the Commands tab's per-command successor model): non-empty adds ` --model <id>` to THIS
    // launch; "" keeps Default (the settings model). Returns the successor's
    // session id ("" == refused/failed — the caller degrades to the classic new-tab spawn so the
    // handover itself is never lost). UI thread only.
    std::wstring TerminalPage::_RestartTabIntoFreshSession(const TerminalApp::Tab& originTab, const ::Agentmaster::SessionInfo& origin, const std::wstring& dir, const std::wstring& title, const std::wstring& initialPrompt, const std::wstring& modelOverride)
    {
        if (!_sessionRegistry || !_hooksBridge || !originTab)
        {
            return {};
        }
        // Native-exe-only policy backstop (mirrors _RestartManagedSession): silent log — the
        // caller's fallback spawn path re-gates and raises the install prompt itself.
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" blocked - no native claude.exe\n");
            return {};
        }
        if (!_PowerShellReady())
        {
            // POWERSHELL7.md: uninstalled under a running session. The origin tab stays as it is.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" blocked - no PowerShell 7\n");
            return {};
        }
        // Resolve the ORIGIN SESSION's pane specifically — by its connection's WT_SESSION == the
        // record's tabToken (the liveness sweep's discipline), NOT the tab's active/first pane: in
        // a user split the focused pane could be a sibling shell, and swapping THAT would replace
        // the wrong pane. A token-less/unmatched walk falls back to the tab's first terminal pane
        // (the single-pane norm).
        const auto tabImpl = _GetTabImpl(originTab);
        const auto rootPane = tabImpl ? tabImpl->GetRootPane() : nullptr;
        if (!rootPane)
        {
            return {};
        }
        TerminalApp::TerminalPaneContent originContent{ nullptr };
        TerminalApp::TerminalPaneContent firstContent{ nullptr };
        rootPane->WalkTree([&](auto&& pane) {
            if (const auto content = pane->GetContent())
            {
                if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                {
                    if (!firstContent)
                    {
                        firstContent = term;
                    }
                    if (!origin.tabToken.empty())
                    {
                        if (const auto ctrl = term.GetTermControl())
                        {
                            if (const auto conn = ctrl.Connection(); conn && ::Agentmaster::TabTokenEq(origin.tabToken, ::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId())))
                            {
                                originContent = term;
                                return true; // found the session's own pane — stop walking
                            }
                        }
                    }
                }
            }
            return false;
        });
        if (!originContent)
        {
            originContent = firstContent;
        }
        TermControl control{ nullptr };
        if (originContent)
        {
            control = originContent.GetTermControl();
        }
        if (!control)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" no terminal pane resolved - in-place restart unavailable\n");
            return {};
        }
        // The _restartPaneConnection NotConnected guard: never HardReset/swap a never-initialized
        // control (Terminal::HardResetWithoutErase derefs a null state machine -> AV; the new
        // connection's first output would hit a null main buffer). Unreachable in practice — the
        // origin just RAN the command, so its control is initialized — but the fire -> UI-hop
        // window is real, so keep the belt.
        if (control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" connection not started - in-place restart unavailable\n");
            return {};
        }

        // "New Session Here -> Default": a FRESH spawn spec — a newly minted id, no resume/fork,
        // hooks wired, the handover content riding as the launch commandline's positional first
        // prompt when the commandline tier fits (else "" here — the caller parks the full
        // document on the successor's queue). The model is Default (the settings model) unless
        // the §6b per-command successor model overrides THIS launch.
        const auto appSettings = ::Agentmaster::LoadAppSettings();
        // PRESETS: a picked successor model/preset takes a new snapshot; none (Default) inherits the ORIGIN's
        // snapshot — the in-place successor continues the same work on the same model. A refusal returns ""
        // (the caller then tries the new-tab path, which refuses the same way and shows the notice once).
        std::optional<::Agentmaster::LaunchArgs> launchArgs;
        std::optional<::Agentmaster::CompiledClaudeLaunch> compiledLaunch;
        std::wstring launchError;
        if (!_ResolveLaunchForSpawn(modelOverride, origin.id, dir, appSettings, launchArgs, compiledLaunch, launchError))
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" launch refused: " + launchError + L"\n");
            return {};
        }
        // Seed workspace trust HERE, at the launch seam — the spec builders are pure and never
        // touch ~/.claude.json (ClaudeSpawn.h). Must precede the spawn so claude's startup
        // trust modal can't park the swapped-in successor.
        ::Agentmaster::PrepareManagedClaudeWorkspace(dir, appSettings);
        const auto spec = ::Agentmaster::BuildClaudeSpawn(dir, title, _hooksBridge->PipeName(), {}, appSettings, {}, ::Agentmaster::SharedEngine().claudeExePath, {}, {}, initialPrompt, compiledLaunch ? &*compiledLaunch : nullptr);
        if (launchArgs)
        {
            ::Agentmaster::StoreLaunchArgs(spec.sessionId, *launchArgs);
        }
        // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): a spec that RESUMES a conversation gets the gate that waits in the tab
        // while another live claude runs it; a fresh launch (this successor's own new id) gets none, and its script is as before.
        const auto holdGate = ::Agentmaster::ConversationHoldGateForSpec(spec);
        const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, spec.commandline, spec.authTokenEnv, holdGate ? &*holdGate : nullptr);
        auto newConn = _BuildAgentConnection(hostedCmd, dir, title, spec.env, /*inheritCursor*/ true);
        if (!newConn)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + ::Agentmaster::ShortId(origin.id) + L" connection build failed - in-place restart unavailable\n");
            return {};
        }

        // Register the successor BEFORE the swap (the _RestartManagedSession discipline: the record
        // carries the NEW connection's WT_SESSION as its tabToken before any liveness/observer pass
        // can see the swapped pane, and _BindClaudeSessionToTab below expects the record — its title
        // pin reads it). Fresh-spawn registration parity with _LaunchClaudeSession: Idle, managed,
        // live, eager tabToken, the cog's Autorunner defaults — PLUS the restore-fresh continuity
        // seeds: the successor continues the SAME work in the SAME tab, so it inherits the origin's
        // inferred working dir + Individual-mode tab color as the best first guess (the
        // inferred-workdir scan replaces them with the successor's own honest inference once it has
        // history of its own).
        ::Agentmaster::SessionInfo info;
        info.id = spec.sessionId;
        info.title = title;
        info.workingDir = dir;
        info.state = ::Agentmaster::SessionState::Idle;
        info.external = false;
        info.live = true;
        info.tabToken = ::Microsoft::Console::Utils::GuidToPlainString(newConn.SessionId());
        info.inferredWorkingDir = origin.inferredWorkingDir;
        info.tabColorHex = origin.tabColorHex;
        info.autorunner.mode = _appSettings.defaultAutorunnerMode;
        info.autorunner.maxAutoSends = _appSettings.maxAutoSends;
        info.autorunner.stopOnError = _appSettings.stopOnError;
        info.autorunner.pauseOnHumanInput = _appSettings.pauseOnHumanInput;
        _sessionRegistry->Upsert(info);

        // SuppressAutoClose parity with _LaunchClaudeSession: the pane must survive pwsh exiting
        // into a readable dead pane (the liveness sweep's design) instead of auto-closing the tab.
        // A pane WE launched already has it; an ADOPTED origin's plain profile pane does not —
        // idempotent either way.
        if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(originContent))
        {
            impl->SuppressAutoClose();
        }

        // The Restart-session swap (upstream's order — see _RestartManagedSession on why there is
        // deliberately NO explicit oldConn.Close() first). HardResetWithoutErase keeps the origin
        // conversation's scrollback readable above the successor; the swap closes the old
        // connection, which shuts the origin claude down.
        control.HardResetWithoutErase();
        control.Connection(newConn);
        _LaneMarkAllDirty(); // UI_THREAD.md §20e: the control's connection changed — the lanes' tab table walks it again
        newConn.Start();

        // ONE bookkeeping seam re-homes the tab onto the successor (see the function comment):
        // archive the origin, re-key the maps, bind the injector, pin the title, re-color,
        // re-attach the overlay, mark started, persist.
        _BindClaudeSessionToTab(originTab, newConn, spec.sessionId, dir, L"handover-here");

        _ScheduleWindowRecordSave(); // the tab's session REF changed in place — capture it (debounced; a crash before it saves degrades to reopening the archived origin)
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[handover-here] " + spec.sessionId + L" replaced " + origin.id + L" in place \"" + title + L"\" cwd=" + dir + L"\n");
        return spec.sessionId;
    }

    // Agentmaster: launch a claude.exe on a ConPTY in `workingDir`, wired for hooks, as a
    // normal terminal tab, and register it so its hook-driven state is tracked. Both the
    // user (keystrokes) and the orchestrator (Autorunner) write the same stdin.
    //
    // If `restored` is set, this RESUMES that conversation (claude --resume <id>) and
    // restores its Auto Testing + autorunner from persistence (DESIGN §13) — so closing and
    // reopening the app brings the session back exactly as it was. `Sent` prompts are kept
    // Sent (never replayed, Correctness Rule #4).
    TerminalApp::Tab TerminalPage::_LaunchClaudeSession(winrt::hstring workingDir, winrt::hstring title, std::optional<::Agentmaster::SessionInfo> restored, const std::wstring& forkFromId, uint32_t insertPosition, const std::wstring& modelOverride, const std::wstring& initialPrompt, const std::wstring& inheritLaunchFromId, const std::wstring& presetSessionId, const std::vector<std::pair<std::wstring, std::wstring>>& extraEnv, ::Agentmaster::LaunchTitleMark titleMark)
    {
        if (!_sessionRegistry || !_hooksBridge)
        {
            // MESSAGING.md §21.23: a remote launch says why (each refusal below does the same: its words go back to the phone
            // in the launch's answer; a launch started at the PC is unaffected — _NoteRemoteLaunchRefusal is a no-op then).
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, L"The window is still starting.");
            return nullptr;
        }

        // Native-exe-only policy: never spawn without a resolved native claude.exe. The UI launch paths
        // already gate with the install prompt; this is the SILENT backstop for the non-UI entry points
        // (window/workspace restore) — they no-op cleanly (log only, no prompt: a reopen re-homes many
        // tabs and must never raise N modals) instead of spawning a doomed ConPTY (a fork/resume is just
        // a launch variant — all funnel through here). EnsureClaudeAvailable re-resolves first, so a
        // claude installed since startup lets a later restore succeed without a relaunch.
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-blocked] no native claude.exe; refusing to spawn \"" + std::wstring{ title } + L"\"\n");
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::ClaudeMissing, {});
            return nullptr;
        }
        // POWERSHELL7.md: the same backstop for PowerShell 7, behind the doors that ask. A window's restore is let through: its tabs
        // are made without starting, and each waits for its own turn at a door.
        if (!_relaunchingRestoredWindowTab && !_PowerShellReady())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-blocked] no PowerShell 7; refusing to spawn \"" + std::wstring{ title } + L"\"\n");
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, ::Agentmaster::PowerShell7MissingText());
            return nullptr;
        }

        std::wstring dir{ workingDir };
        if (dir.empty())
        {
            wchar_t up[MAX_PATH];
            const DWORD n = ::GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
            dir = (n > 0 && n < MAX_PATH) ? std::wstring{ up, n } : std::wstring{ L"C:\\" };
        }

        std::wstring ttl{ title };
        // Agentmaster (AI_TITLES.md): whether the caller passed no title, so the one below is DERIVED from the folder — only such
        // a new session may get an AI title at its first prompt (a title someone gave is never replaced).
        const bool titleDerived = ttl.empty();
        if (ttl.empty())
        {
            // Smart tab/session name: walk past generic bin/obj/Debug/... segments to the first
            // meaningful folder, then apply the cog's configured naming technique + case/underscore
            // transforms (DeriveSessionTitle / TabTitleNaming — read fresh from settings.json).
            ttl = ::Agentmaster::DeriveSessionTitle(dir);
        }

        // Restore resumes the EXACT session this tab recorded — the WindowRecord stored its id, so we know
        // it. We do NOT redirect to a heuristic "continuation tail". That inference was purely timing-based
        // (a same-cwd session that merely started soon after) and is unsound: there is no solid on-disk
        // signal for a /clear/compact/plan successor — /compact is IN-PLACE (no new id), /clear leaves NO
        // link to its successor, and a plan-restart child references its PARENT (backward), never forward.
        // So the old "tail" was really just the next INDEPENDENT session the user started in this busy dir,
        // which merged unrelated conversations onto one tab. Resume what was recorded. (A tab hosts exactly
        // ONE session.) [Agentmaster]
        const std::wstring resumeTargetId = (restored && !restored->id.empty()) ? restored->id : std::wstring{};
        // One tab = one session (the conflict the chain creates): if this window already hosts a tab bound
        // to the conversation we'd resume, another archived ref chained to the SAME live conversation.
        // Don't spawn a second claude on it — two claude.exe appending one transcript corrupt each other —
        // the existing tab IS this session. (Reached on the multi-tab window-restore path; a lone
        // Archive-restore of an already-open session likewise no-ops. The null return tells callers to
        // count it skipped, not as a freshly homed tab.)
        if (!resumeTargetId.empty() && _claudeTabs.find(resumeTargetId) != _claudeTabs.end())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[restore-dedup] " + resumeTargetId + L" already hosted in this window — skipping duplicate resume (a tab can't be two sessions)\n");
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, L"A tab of this session is open in the window already, but the session is not running there; open that tab at the PC.");
            return nullptr;
        }
        // Resume ONLY if Claude actually has a saved conversation for the (tail) id. A session that was
        // opened but never received a prompt — or whose transcript vanished — has none, so `claude
        // --resume <id>` would fail with "No conversation found" and the tab would die (exit code 1); it
        // is re-launched FRESH instead, under the SAME id (restoreFresh below; PERSISTENCE.md §16), keeping
        // the working dir + Auto Testing. (Correctness Rule #6: restore == resume, never replay.)
        // OBSERVER.md §21: a conversation a LIVE Claude Code background job is running exists even before its transcript does
        // (a job that has just started): the launch must attach to it (BuildClaudeSpawn's background-job lookup), never start a
        // fresh conversation under the same id beside the running job.
        const std::wstring liveJobForResume = resumeTargetId.empty() ? std::wstring{} : ::Agentmaster::FindLiveBackgroundJobId(resumeTargetId);
        const bool wantResume = !resumeTargetId.empty() && (!liveJobForResume.empty() || ::Agentmaster::ClaudeConversationExists(resumeTargetId));
        const std::wstring resumeId = wantResume ? resumeTargetId : std::wstring{};
        // Agentmaster (restore a NEVER-MESSAGED fork): a fork's OWN transcript (<id>.jsonl) is written
        // only on its FIRST turn, so a fork the user created but never sent a message to has NO transcript
        // — wantResume is false and a plain restore would spawn a brand-new EMPTY conversation, silently
        // LOSING the forked branch (the "(fork)" tab returns blank, with a churned id, on EVERY restart —
        // observed live as one "(fork)" title hitting [restore-fresh] over and over). When the record
        // remembers its fork SOURCE (the PERSISTED forkParentId) and that source still has a transcript,
        // RE-FORK from it into the SAME id — re-materializing the identical branch, identity + the
        // WindowRecord tab ref preserved (BuildClaudeSpawn forks into forkIntoId rather than minting).
        // Gated on !wantResume, so a fork that LATER got its own transcript is always resumed, never
        // re-forked off its now-divergent source; if the source ALSO vanished, fall through to a fresh
        // launch (the best possible). A GENUINE in-progress fork (forkFromId) takes precedence — only a
        // RESTORE (restored set) with no explicit fork can re-fork.
        std::wstring effectiveForkFrom{ forkFromId };
        std::wstring forkIntoId; // re-fork TARGET = the fork's existing id (preserve identity); empty => mint (genuine fork)
        if (effectiveForkFrom.empty() && !wantResume && restored && !restored->forkParentId.empty() &&
            ::Agentmaster::ClaudeConversationExists(restored->forkParentId))
        {
            effectiveForkFrom = restored->forkParentId;
            forkIntoId = resumeTargetId; // == restored->id (a transcript-less fork has no continuation redirect)
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[restore->refork] " + resumeTargetId + L" has no transcript \x2014 re-forking from source " + effectiveForkFrom + L" into the same id (never-messaged fork; identity preserved)\n");
        }
        // MESSAGING.md §21.17: a FRESH launch whose caller chose the id (the Telegram bot's new-thread picker, which binds the
        // user's thread to it before this tab exists) takes it as the spawn's target — BuildClaudeSpawn honors a target for a
        // fresh launch as it does for a re-fork. Never for a restore, a resume or a fork: those ids are decided above.
        if (!presetSessionId.empty() && !restored && effectiveForkFrom.empty() && forkIntoId.empty())
        {
            forkIntoId = presetSessionId;
        }
        // Agentmaster (PERSISTENCE.md §16 — a restore never re-keys a session): a RESTORED record whose conversation has no
        // transcript, and no fork source to re-fork from, starts a FRESH conversation under its OWN id (`claude --session-id
        // <id>`), the way "Restart session" already does (BuildClaudeRelaunch). It used to mint a NEW id and remove the old
        // record (the block after the Upsert below), which made a wrong "no transcript" destructive: the lookup runs for every
        // reopened tab at startup, so a Claude config folder that could not be listed then (an unmounted drive, a
        // CLAUDE_CONFIG_DIR this process does not see, a path past MAX_PATH) re-keyed every tab, dropped every record, and left
        // the tags, the favorite and the Telegram topic behind on ids nothing pointed at any more. With the id kept, a lookup
        // that missed a transcript that IS there fails harmlessly: Claude refuses an id whose transcript exists ("Session ID
        // ... is already in use") and the tab says so, and nothing in the profile changes. Collision-free otherwise, for the
        // same reason as the re-fork: an id with no transcript is unused on disk.
        const bool restoreFresh = restored && !resumeTargetId.empty() && !wantResume && effectiveForkFrom.empty();
        if (restoreFresh && forkIntoId.empty())
        {
            forkIntoId = resumeTargetId;
        }
        // forkFromId / a restore re-fork overrides resume/fresh: BuildClaudeSpawn forks the source
        // conversation into the target id (the source transcript is untouched). A genuine fork mints a new
        // id; a re-fork reuses the fork's existing id (forkIntoId). Launch the NATIVE claude.exe by full
        // path (resolved once at engine init; exe-only policy). CreateProcessW appends only ".exe" and
        // ignores PATHEXT, so the full path is mandatory. This is reached ONLY when ClaudeAvailable() (the
        // Manager gates launch/new/fork/resume otherwise), so claudeExePath is non-empty here; the empty
        // bare-token fallback never executes.
        // initialPrompt (COMMANDS.md — the /handover successor): rides the commandline as the trailing
        // positional prompt claude submits as the FIRST turn. FRESH launches only — a restore/resume
        // must never re-submit it (its turn already ran and lives in the transcript), and no restore
        // path passes one; the guard makes that structural rather than conventional.
        const std::wstring launchPrompt = (restored || !resumeId.empty()) ? std::wstring{} : initialPrompt;
        const auto appSettings = ::Agentmaster::LoadAppSettings();
        // PRESETS (HARNESSES.md §7): what this launch runs. A menu pick (modelOverride: "@<presetId>" or a
        // model id) takes a NEW snapshot; no pick reuses the snapshot of the session this launch continues —
        // the resumed / restored session itself first (a re-forked fork included), else the fork source, else
        // the /handover origin. A refusal (no key, no Base URL, a deleted preset) spawns NOTHING: falling back
        // to the user's Claude login would silently change both the model and the account that pays.
        const std::wstring launchInheritFrom = !resumeTargetId.empty() ? resumeTargetId : (!effectiveForkFrom.empty() ? effectiveForkFrom : inheritLaunchFromId);
        std::optional<::Agentmaster::LaunchArgs> launchArgs;
        std::optional<::Agentmaster::CompiledClaudeLaunch> compiledLaunch;
        std::wstring launchError;
        if (!_ResolveLaunchForSpawn(modelOverride, launchInheritFrom, dir, appSettings, launchArgs, compiledLaunch, launchError))
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-blocked] " + (modelOverride.empty() ? (L"inherited from " + ::Agentmaster::ShortId(launchInheritFrom)) : (L"target " + modelOverride)) + L": " + launchError + L" (\"" + ttl + L"\" cwd=" + dir + L")\n");
            _PromptPresetLaunchError(launchError); // a remote launch records the refusal instead of the dialog (MESSAGING.md §21.23)
            return nullptr;
        }
        // Seed workspace trust HERE, at the launch seam — the spec builders are pure and never
        // touch ~/.claude.json (ClaudeSpawn.h). This is the shared seam for fresh launch / resume /
        // fork / restore / handover, so all of them get the seed exactly as before.
        ::Agentmaster::PrepareManagedClaudeWorkspace(dir, appSettings);
        // Agentmaster (HOOKS.md "API-error turns"): a RESUME of a restored record whose turn died on an API error gets
        // the rewind line before this connection can start, so its claude continues the turn (_RewindApiErrorBeforeRestore
        // — pre-filtered on the record's state, a no-op for every healthy restored tab).
        // OBSERVER.md §21: never for a conversation a live Claude Code background job is running — the spec below ATTACHES to
        // that job, and a line appended beside its running claude would be the two-writers case the rewind exists to avoid.
        if (wantResume && restored && liveJobForResume.empty())
        {
            _RewindApiErrorBeforeRestore(*restored, appSettings);
        }
        // Agentmaster (PERSISTENCE.md §14 "Claude Code's age bound"): a reopened window's tab whose session was busy when
        // Agentmaster went down must see its interrupted turn CONTINUE, but Claude Code re-runs one only while the conversation's
        // last message is younger than CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS — the owner's settings say 5 days, counted
        // from the last message, so a turn that waited days on a question before the stop (d8fab464, 2026-12-05) was resumed
        // at every start and never continued. This one start lifts the bound through the content-addressed launch settings
        // file (the hooks plus this env, as a preset's — a --settings value beats the owner's settings files): the compiled
        // launch is created for a plain session (no preset, no model pick: it then adds nothing but the file). Never for a
        // resume the user asks for from the history (_relaunchingRestoredWindowTab), a fork / re-fork, or an attach: the
        // owner's bound exists so an OLD session does not continue a turn by itself when it is opened again.
        if (restored && ::Agentmaster::RestoreWakeLiftsResumeAgeBound(_relaunchingRestoredWindowTab, wantResume && effectiveForkFrom.empty() && liveJobForResume.empty(), *restored))
        {
            if (!compiledLaunch)
            {
                compiledLaunch.emplace();
            }
            // Replace a value a preset set, else add it: the bound has ONE value per launch.
            bool replaced = false;
            for (auto& kv : compiledLaunch->settingsEnv)
            {
                if (kv.first == ::Agentmaster::kResumeInterruptedTurnMaxAgeEnv)
                {
                    kv.second = std::wstring{ ::Agentmaster::kRestoreWakeResumeMaxAgeMs };
                    replaced = true;
                }
            }
            if (!replaced)
            {
                compiledLaunch->settingsEnv.emplace_back(std::wstring{ ::Agentmaster::kResumeInterruptedTurnMaxAgeEnv }, std::wstring{ ::Agentmaster::kRestoreWakeResumeMaxAgeMs });
            }
            compiledLaunch->sessionSettings = true;
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[restore-wake] " + ::Agentmaster::ShortId(restored->id) +
                                                            L" was busy when Agentmaster went down: its start lifts Claude Code's interrupted-turn age bound (" +
                                                            std::wstring{ ::Agentmaster::kResumeInterruptedTurnMaxAgeEnv } + L"=" + std::wstring{ ::Agentmaster::kRestoreWakeResumeMaxAgeMs } +
                                                            L" in its launch settings file), so a turn that waited before the stop still continues\n");
        }
        const auto spec = ::Agentmaster::BuildClaudeSpawn(dir, ttl, _hooksBridge->PipeName(), resumeId, appSettings, effectiveForkFrom, ::Agentmaster::SharedEngine().claudeExePath, forkIntoId, {}, launchPrompt, compiledLaunch ? &*compiledLaunch : nullptr);
        // OBSERVER.md §21: the spec ATTACHES (`claude attach <job>`) when a live Claude Code background job runs the resumed
        // conversation (the builder asked the background-job lookup): this tab SHOWS a running conversation, it reloads nothing.
        const bool attaching = !spec.attachJobId.empty();
        if (launchArgs)
        {
            // The session keeps its snapshot for life (resume / restart / fork / handover all reuse it). A
            // resume re-stores the identical value — a deduplicated no-op in the session store; a restore-
            // fresh or a fork stores it under its NEW id, which is how the new id inherits it.
            ::Agentmaster::StoreLaunchArgs(spec.sessionId, *launchArgs);
        }

        // Build the ConPTY connection (commandline = claude + our hooks settings; child env = spec.env
        // [CCMGR_SESSION_ID + CCMGR_HOOK_PIPE + the cog's global env] plus this window's AM_SESSION
        // ownership stamp, added by the shared builder), then hand it to the normal terminal-pane path as
        // an existing connection. The default profile only supplies appearance; the process/cwd/env are
        // ours. _BuildAgentConnection is the one builder shared by launch, codex-launch, and the restart.
        //
        // Host claude INSIDE an interactive pwsh (a managed session is "claude run from a pwsh terminal"):
        // the ConPTY root is pwsh, which execs claude and -NoExit's to a live prompt when claude quits, so
        // Ctrl+C / /exit drops to `PS <cwd>>` at the working dir instead of the connection dying into a
        // "press Enter to restart" dead pane that mis-replays the launch at the wrong cwd. The observer
        // still binds it (FindDescendantByImage is descendant-OR-self, so claude.exe as a CHILD of pwsh
        // correlates like a hand-typed one); spec.env (CCMGR_* / AM_SESSION) rides pwsh and is inherited by
        // claude; --settings is inside spec.commandline. (BuildPwshHostedCommandline; pwsh resolved once at
        // engine init.) spec.authTokenEnv (PRESETS): the host script moves a preset's key into
        // ANTHROPIC_AUTH_TOKEN for the claude call only.
        // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): a RESUME (a restored tab, a Sessions-page or Telegram resume, a
        // reopened window's dormant tab) gets the gate that waits in the tab while another live claude runs the conversation —
        // whenever the tab actually starts (its first layout, an Activate, a wake), not only now. A fresh launch, a fork or an
        // attach to a background job gets none (ConversationHoldGateForSpec), and its script is as before.
        const auto holdGate = ::Agentmaster::ConversationHoldGateForSpec(spec);
        const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, spec.commandline, spec.authTokenEnv, holdGate ? &*holdGate : nullptr);
        // Agentmaster (HOOKS.md "Interrupted turns", situation B): a caller's extra variables go AFTER the spec's own, so they
        // win (_BuildAgentConnection inserts in order, the last value of a name replacing an earlier one) — a fork whose source's
        // API error was taken back gets CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 here. Every other launch passes none.
        auto connectionEnv = spec.env;
        connectionEnv.insert(connectionEnv.end(), extraEnv.begin(), extraEnv.end());
        auto connection = _BuildAgentConnection(hostedCmd, dir, ttl, connectionEnv);

        Microsoft::Terminal::Settings::Model::NewTerminalArgs newTerminalArgs{};
        const auto pane = _MakePane(newTerminalArgs, winrt::TerminalApp::Tab{ nullptr }, connection);
        if (!pane)
        {
            // Silent before: a null pane (ConPTY/tab build failed) produced no tab AND no trace — a launch
            // that "did nothing". Record it so a vanished spawn is diagnosable (the registry upsert + the
            // [spawn]/[fork]/[resume] success line below never ran).
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-fail] " + spec.sessionId + L" \"" + ttl + L"\" cwd=" + dir + L" (pane build returned null \x2014 no tab created)\n");
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, L"The PC could not create the terminal tab.");
            return nullptr;
        }

        // Agentmaster: suppress the profile's closeOnExit auto-close for this Claude pane.
        // The ConPTY root is now pwsh (it hosts claude), so this fires when the user EXITS pwsh
        // (claude quitting just drops to the pwsh prompt — the connection stays alive). When pwsh
        // does exit, the pane must NOT auto-close: the liveness sweep (_LaneArchiveDead) intentionally leaves dead
        // tabs open for the user to read while archiving the session. Without this, a graceful exit
        // fires CloseRequested → Pane::Close() → Tab::Closed → _RemoveTab, bypassing the design.
        pane->WalkTree([](auto&& p) {
            if (const auto content = p->GetContent())
            {
                if (const auto term = content.try_as<winrt::TerminalApp::TerminalPaneContent>())
                {
                    if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(term))
                    {
                        impl->SuppressAutoClose();
                    }
                }
            }
        });

        // insertPosition (default -1) places the tab: -1 -> end/NewTabPosition; a tab-context-menu
        // "New Session Here" / "Fork session" passes clickedIndex+1 so the new tab lands next to it.
        const auto tab = _CreateNewTabFromPane(pane, insertPosition);
        if (tab)
        {
            // Map sessionId -> tab so the Manager can Activate (jump) / Kill it.
            _claudeTabs[spec.sessionId] = winrt::make_weak(tab);
        }

        // Register the session (restoring its queue + autorunner if resuming) and bind its
        // stdin injector. Correctness Rule #3: the injector is bound to THIS session's id.
        ::Agentmaster::SessionInfo info = restored ? *restored : ::Agentmaster::SessionInfo{};
        info.id = spec.sessionId;
        info.title = ttl;
        info.workingDir = dir;
        // Agentmaster (crash/restore state fidelity — Rule #16): a REOPENED session (window-restore, or a
        // Sessions-browser resume) keeps its persisted "needs you" state (WaitingForInput / NeedsApproval)
        // so a crash doesn't drop the "which sessions need me" triage; in-flight/ended states normalize to
        // Idle (a --resume'd claude waits, it doesn't continue the interrupted turn, and the scanner's
        // primed-cursor gate would strand a seeded Running — RestoredSessionState). A FRESH spawn (no
        // `restored`) is Idle. `info` was copied from *restored above, so info.state == restored->state
        // here. The SessionScanner refines the seed from the transcript tail; hooks own it live the instant
        // the tab is activated (claude resumes -> SessionStart -> Idle).
        // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"): BEFORE the normalization below throws
        // it away, remember whether the record still said that a turn was in flight (a record archived
        // mid-turn in this run and resumed now; a record the sessions.json load already flagged keeps
        // its flag). The scanner needs it to tell a turn that was cut off from one the user stopped
        // (RestoredMidTurnFlag). A fresh spawn has no earlier turn: false.
        info.midTurnAtRestore = restored ? ::Agentmaster::RestoredMidTurnFlag(info.state, info.midTurnAtRestore) : false;
        info.state = restored ? ::Agentmaster::RestoredSessionState(info.state) : ::Agentmaster::SessionState::Idle;
        // Keep the persisted question-guard flag consistent with the (normalized) state: preserved for a
        // restored WaitingForInput-on-a-question (so the Autorunner queue stays held and can't auto-answer
        // it), dropped when the state is Idle — a fresh spawn (no `restored`) OR a Running-interrupted
        // record whose stale flag would otherwise falsely hold the queue. (RestoredQuestionFlag, Rule #16.)
        info.lastMessageWasQuestion = restored ? ::Agentmaster::RestoredQuestionFlag(info.state, info.lastMessageWasQuestion) : false;
        if (attaching && restored)
        {
            // OBSERVER.md §21: an ATTACH shows a conversation a live Claude Code background job is running right now, so none of
            // the restore normalization above applies: the state is the one the job's hooks keep live (a busy job stays
            // Running), the tail is never read as a CUT-OFF turn (it is not cut off — the job runs it, and until the observer's
            // first sight of this tab no pid of ours would vouch for it), and the question flag stays the job's. The record is
            // no longer DETACHED: this tab shows the job from now on (the observer confirms it at its next survey).
            info.state = restored->state;
            info.midTurnAtRestore = false;
            info.lastMessageWasQuestion = restored->lastMessageWasQuestion;
            info.bgDetached = false;
            info.bgJobId = spec.attachJobId;
        }
        if (restoreFresh)
        {
            // PERSISTENCE.md §16: the record keeps its id (and with it the queue, the runner mode, the title, the tags), but the
            // CONVERSATION is new and has no history: no turn in flight (so neither the restore wake nor the cut-off reader acts
            // on it — the old id-change made the wake see "nothing to wake"), no question waiting, and the state of a fresh
            // session. The draft memory rides on (an unsent draft was never part of any conversation).
            info.midTurnAtRestore = false;
            info.lastMessageWasQuestion = false;
            info.state = ::Agentmaster::SessionState::Idle;
        }
        info.external = false; // we own this tab's ConPTY -> managed, not an adopted session
        info.live = true; // OPEN: has a live tab/claude now -> shows on the Triage Board (not Archived)
        // Agentmaster: stamp the hosting ConPTY's WT_SESSION (== the wire tabToken hooks will report)
        // EAGERLY, not lazily on the first hook — GuidToPlainString here is byte-identical to the
        // connection's WT_SESSION env (same fn, same guid), so the first real hook's tabToken write is
        // a no-op. This is what the --fork-session source-id-echo guard keys on (SessionInfo::forkParentId
        // / SessionRegistry::OnHookEvent): a fork's FIRST SessionStart arrives under the SOURCE id
        // BEFORE this session's own first hook, so the fork must already know its tabToken for the guard
        // to recognize + drop that echo (else its tab is wrongly re-homed onto the source conversation).
        info.tabToken = ::Microsoft::Console::Utils::GuidToPlainString(connection.SessionId());
        // Remember the fork SOURCE (PERSISTED) when this launch is a (re-)fork — it drives BOTH the
        // source-id echo guard above AND restoring this fork later if it is never messaged (a fork's own
        // transcript isn't written until its first turn). Clear it otherwise so a plain resume / fresh
        // launch never carries a stale source: a fork that already has its own conversation must be
        // RESUMED, not re-forked off a now-divergent source (the registry's first-own-hook clear also
        // retires it live the moment the fork produces content).
        if (!effectiveForkFrom.empty())
        {
            info.forkParentId = effectiveForkFrom;
            // Tab color modes: a fork INHERITS its source's inferred working dir (when the source is
            // a session the registry knows and this fork has none of its own — a fresh fork always
            // has none; a re-fork may carry its previously-persisted one, which wins). A fork's own
            // transcript doesn't exist until its first turn, so without this the fork would key its
            // color on the launch cwd and wear a DIFFERENT color than the parent conversation it just
            // branched from (the reported fork-color mismatch) until the first message + the next
            // inference pass. The fork's transcript is a verbatim copy of the parent's at fork point,
            // so the parent's inference IS the fork's correct starting inference; the scan re-derives
            // it from the fork's own history once one exists. Mode-agnostic data copy (consulted
            // while the session INFERS — SessionInfersWorkingDir: the Inferred mode, or a home-dir
            // launch in any mode). A source unknown to the registry (an
            // adopt-external fork) is covered by the scan's parent-transcript fallback instead.
            if (info.inferredWorkingDir.empty() && _sessionRegistry)
            {
                if (const auto src = _sessionRegistry->Get(effectiveForkFrom); src && !src->inferredWorkingDir.empty())
                {
                    info.inferredWorkingDir = src->inferredWorkingDir;
                }
            }
        }
        else
        {
            info.forkParentId.clear();
        }
        if (!restored)
        {
            // A NEW session inherits ALL the global Autorunner defaults from the cog.
            info.autorunner.mode = _appSettings.defaultAutorunnerMode;
            info.autorunner.maxAutoSends = _appSettings.maxAutoSends;
            info.autorunner.stopOnError = _appSettings.stopOnError;
            info.autorunner.pauseOnHumanInput = _appSettings.pauseOnHumanInput;
            // Agentmaster (new-session sort placement): a NEW session — a fresh spawn ("Open New Session
            // Here" / the launch bar / a /handover successor) or a FORK (the tab menu, a card menu, the
            // Sessions page, an adopt-fork) — starts its activity anchor at its CREATION instant, so its
            // card lands at the TOP of MOST ACTIVE (right under the Running cards that mode pins above
            // everything) and MOST RECENT, and stays there until another session's activity overtakes it.
            // Both orders read this value while the session has no transcript activity or turn stamps yet
            // (MakeSortKey's fallback). Without it the new card sat at the BOTTOM — a fresh spawn until its
            // first SessionStart hook landed, a fork until its OWN first hook, usually its first prompt
            // (its startup SessionStart arrives under the SOURCE id and is dropped whole by the
            // fork-echo guard) — and the side panel's ⌖ scroll-to-tab, which follows the newly selected
            // tab, scrolled the card list all the way down to it. Restored/resumed sessions are
            // deliberately NOT stamped: they keep their persisted anchor, and their transcript's own
            // activity orders them.
            // Monotonic max, the field's discipline everywhere (OnHookEvent): a later hook's wire ts
            // overwrites it, and nothing here can move an existing value backward.
            const int64_t createdNowMs = SessionCreationNowUnixMs();
            if (createdNowMs > info.lastActivityUnixMs)
            {
                info.lastActivityUnixMs = createdNowMs;
            }
            // Agentmaster (MESSAGING.md §21.25): the session's CREATION stamp, set once and never moved — the Telegram bot's
            // new-thread wizard ranks tabs by it ("the newest tab in this folder", a window's "last tab created"). A record
            // that already carries one keeps it (a caller-chosen id the registry knew).
            if (info.createdUnixMs == 0)
            {
                info.createdUnixMs = createdNowMs;
            }
            // Agentmaster (AI_TITLES.md — AI session titles): a NEW conversation whose title was derived above gets the AI-title
            // MARK — its derived title — when the switch for its origin is on (_remoteLaunchInFlight: the phone asked for this
            // launch, AppSettings::aiTitleTelegramSessions, default on; every other launch aiTitleOtherSessions, default off). The
            // titler (SessionTitler.cpp) names the session at its first real prompt and only while its title still IS the mark,
            // so a rename before or during the naming always wins. A fork keeps its "(fork)" name: never marked. The settings
            // are this launch's fresh read (appSettings), so a switch flipped in the cog applies to the very next launch.
            // AI_TITLES.md §14: a launch dialog decides for itself (titleMark). It saw the title the session opens with: one the
            // user typed or picked, or one written from the first message, is the session's; anything else — a suggestion left
            // alone, a fork's "(fork)" — is open, and the first prompt names the session, a fork too.
            if (titleMark == ::Agentmaster::LaunchTitleMark::Open ||
                (titleMark == ::Agentmaster::LaunchTitleMark::ByRule &&
                 ::Agentmaster::AiTitle::AiTitleWantedAtLaunch(!titleDerived, !effectiveForkFrom.empty(), false, _remoteLaunchInFlight,
                                                               appSettings.aiTitleTelegramSessions, appSettings.aiTitleOtherSessions)))
            {
                info.aiTitlePendingFrom = ttl;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[ai-title] " + ::Agentmaster::ShortId(spec.sessionId) + L" marked: \x201C" + ttl + L"\x201D is named at its first prompt (" +
                                                                (_remoteLaunchInFlight ? L"a Telegram launch" : L"a launch at the PC") + L")\n");
            }
        }
        else
        {
            // Agentmaster (the runner's mode is PER SESSION and persisted — the owner's rule of 2026-10-26: "we need the
            // mode per session persisted"): an OPENED session — a window reopen's re-home, the Sessions page's Resume
            // here, a restore-fresh or re-fork of a restored record — KEEPS the Prompt Queue Runner mode it was saved with
            // (`autorunner.mode` in sessions.json), its queue and its backstops, so a queue the user left Paused never
            // starts sending by itself after a restart. (Until 2026-10-26 this branch re-stamped the cog's default on
            // every opened session too: "all new OR opened sessions run on the default".) The DEFAULT stays for
            // sessions that are new to Agentmaster: a fresh launch or fork (the branch above), a registry-minted adopt /
            // `/clear` successor (SessionRegistry's _defaultAutorunnerMode), and an on-disk session resumed for the first
            // time, which _ResumeSessionFromDisk seeds with the cog's defaults before it reaches this seam. Codex
            // restores keep their own Off (see _LaunchCodexSession).
            // The per-run send counter is zeroed, so a reopened plan isn't instantly capped by a lingering in-memory
            // autoSendsThisRun (it is transient: a record loaded from disk starts at 0 anyway).
            info.autorunner.autoSendsThisRun = 0;
            // Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): a hold is part of the session's persisted mode
            // ("Paused → Auto on your next message": mode Off, interruptHeldMode + the marker's stamp as the resume
            // anchor, saved since 2026-10-26), so it is kept here too — the user's next message after the reopen resumes
            // the mode they had chosen, exactly as it would have without the restart. Claude Code counts an Esc-ed turn
            // as finished on resume (memory interrupted-turn-questions), so nothing but the user's own message resumes it.
            // The ERROR HOLD (DELIVERY.md §22) is kept the same way, and this reopen may be what ends it: once the claude
            // started here runs out of Error, Scheduler::OnObserved gives the mode back.
        }
        _sessionRegistry->Upsert(info);

        // The spawned id used to differ from the restored record's id in two cases: restore-FRESH (the
        // transcript was gone, so a new conversation id was minted) and a continuation REDIRECT (a chain tail,
        // an id distinct from the persisted ancestor). Neither happens any more: restore-fresh keeps the
        // record's id (restoreFresh above — PERSISTENCE.md §16: a wrong "no transcript" must never drop a
        // record), the redirect was removed, and a re-fork (forkIntoId) forks back into restored->id. So for
        // a restore this block is a no-op; it stays as the belt for any future path that re-keys a restored
        // session: then the new (live) record is keyed by the spawned id and the old archived record under
        // restored->id is stale — dropped so it doesn't linger as a duplicate/ancestor.
        // Tab color modes: the new record deliberately KEEPS the old one's inferredWorkingDir (it rode
        // the *restored copy above) as a CONTINUITY seed — a restore-fresh reopens the same work in the
        // same dir, so the old inferred color is the best first guess; the inferred-workdir scan
        // replaces it with the NEW conversation's own honest inference (usually the cwd at first — no
        // file ops yet) on its first pass after the first turn. Same continuity applies to tabColorHex
        // in Individual mode (the fresh conversation keeps the tab's color).
        if (restored && !restored->id.empty() && restored->id != spec.sessionId)
        {
            // PENDING_INPUT.md §2c: the draft memory rode the *restored copy onto the new id, so the paste
            // journal that backs its placeholders must follow it BEFORE Remove drops the old id's journal
            // (a same-run close -> restore-fresh; after an app restart there is no journal to move).
            _sessionRegistry->MovePasteJournal(restored->id, spec.sessionId);
            _sessionRegistry->Remove(restored->id);
        }

        _sessionRegistry->SetInjector(spec.sessionId, [connection](const std::wstring& text) {
            const auto* begin = reinterpret_cast<const char16_t*>(text.data());
            connection.WriteInput(winrt::array_view<const char16_t>{ begin, begin + text.size() });
        });
        // Agentmaster (PENDING_INPUT.md §9 — the DRAFT SWAP): bound in lockstep with the injector, and
        // by THIS window, because only the window hosting the control can read its input box or block
        // its keyboard. Every prompt-submit path reaches it through SessionRegistry::SubmitPrompt.
        // weak_ref, not `this`: a send can arrive from the scheduler thread long after the page went
        // away, and the registry outlives every window (it is process-wide, M9).
        _sessionRegistry->SetPromptSubmitter(spec.sessionId, [weakThis{ get_weak() }](const ::Agentmaster::PromptSubmission& submission) -> bool {
            const auto self = weakThis.get();
            return self ? self->_AcceptPromptSubmission(submission) : false; // gone => not accepted; the caller rolls back (Rule #4)
        });
        // Agentmaster (DELIVERY_PLAN.md R8 — the VERIFIED PRESSER): the Enter-retry watchdog's lone
        // Enter routed through a live box read at press time. Same lifetime as the submitter; the
        // handler self-marshals (fire_and_forget), so the scheduler worker never blocks on the UI.
        _sessionRegistry->SetEnterPresser(spec.sessionId, [weakThis{ get_weak() }](const std::wstring& pressId, const std::wstring& promptId, const std::wstring& promptText) {
            if (const auto self = weakThis.get())
            {
                self->_PressEnterForWatchedPrompt(pressId, promptId, promptText);
            }
        });

        // Agentmaster (PENDING_INPUT.md §10 — the restore RE-FILL): a REOPENED record carrying a
        // persisted unsent-draft memory gets it typed back into the fresh claude's input box once the
        // tab actually starts — the /handover-standby fill (bracketed paste, NO submit CR), so the
        // draft survives the restart as a real box draft instead of a display-only memory that
        // revalidation clears ~5s after the tab starts. Armed HERE because this is the one seam every
        // reopen path funnels through (Sessions-browser resume, window-restore rehome, re-fork,
        // restore-fresh — the fresh conversation keeps the dir + queue, and an unsent draft was never
        // part of any conversation, so it carries too); a fresh spawn / fork has no memory, making
        // this a restored-record no-op. The arm instant is the takeover baseline: any prompt
        // submitted at/after it (user, autorunner, /handover) means the session is owned and the
        // pump hands off (RestoredDraftSessionTakenOver). _ArmDraftRestore expands the memory's
        // paste placeholders off-thread first (or refuses — never a lossy literal re-type, the §9
        // rule) and only then arms the pump's map on the dispatcher. The resolve is STRICT here and
        // consults the session's paste JOURNAL first (§2c — present for a same-run close -> resume,
        // gone after an app restart, when the paste-cache is the only fallback).
        // OBSERVER.md §21: not for an ATTACH — the background job's own input box is shown as it is, and the remembered draft is
        // what that box held (or still holds): typing it again would double it.
        if (!attaching && _appSettings.restoreDraftOnResume && !info.pendingInput.empty())
        {
            _ArmDraftRestore(spec.sessionId, info.pendingInput, _sessionRegistry->PasteJournal(spec.sessionId), DraftFillOrigin::Resume, std::wstring{});
        }

        // Agentmaster (HOOKS.md "Background work a restart stopped — the wake"): a RESUME of the session's own conversation — a
        // reopened window's tab, a Sessions-page or AI-search resume, Telegram's reactivate — watches the new claude's first lines
        // for background work its last turn waited on that the restart stopped (TerminalPage.AgentBgWake.cpp). Never a fork or a
        // re-fork (the notices would be the SOURCE's, whose claude may still run that work: the user's "excluding forks"), never
        // an attach (the background job runs on), never a fresh conversation (nothing ran to stop). Armed BEFORE
        // _TrackSessionStarted below: a dormant tab's watch starts its clocks when the control starts its connection.
        if (wantResume && !attaching && effectiveForkFrom.empty())
        {
            _ArmBackgroundWorkWake(spec.sessionId, L"resume", false);
        }

        // Agentmaster (HOOKS.md "Interrupted turns"): a REOPENED fork whose user chose "Fork interrupted" and that was not
        // stopped for good yet (a background tab never visited, an app closed before the Esc, a stop whose fork would still
        // continue on its next start) continues its source's turn again when this connection starts — a re-fork reads the
        // source anew — so the stop watch follows it here. A fresh fork arms its watch in its own seam (the flag is set after
        // this launch returns).
        // OBSERVER.md §21: never for an ATTACH — the turn running there is the background job's live work, not a turn this
        // launch would continue by itself, and the watch's Esc would interrupt it.
        if (restored && info.stopForkedTurn && !attaching)
        {
            _ArmForkTurnStop(spec.sessionId, L"restore");
        }

        // Agentmaster: a session's title is ONE value — the Explorer-tree name, the persisted
        // SessionInfo.title, and the WT tab title are the same thing. Pin the tab to it now
        // (SetTabText) so the tab strip shows the managed name instead of floating with claude's
        // volatile OSC title; a later tab rename writes back through _SyncClaudeTitleFromTab, and an
        // Explorer-tree rename re-pins it through _RenameClaudeSession.
        if (tab)
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                _SetClaudeTabTextPinned(impl, winrt::hstring{ ttl }); // pinned: registry->tab, no write-back
            }
            // Tab color (mode-aware): per-dir (default, the dir's persisted/auto color), per-session
            // (Individual), or per-inferred-dir — the one paint seam (_ApplySessionTabColor).
            _ApplySessionTabColor(tab, spec.sessionId, dir);
            // Per-tab "link badge" overlay (TAB_OVERLAY.md): top-right status HUD for this session.
            _AttachClaudeOverlay(tab, spec.sessionId);
            // Tab status dot: seed the strip dot from the (just-upserted) session's state — Idle
            // gray for a fresh launch/restore; the registry observer recolors it live from here.
            // Agentmaster (eager-init): a just-created tab's control is NotConnected, so the session is
            // DORMANT until it starts — seed the HALF-HOLLOW dot (a window-restored background tab stays
            // dormant; a focused new/resumed tab flips to the full dot the instant its control inits, via
            // _TrackSessionStarted below). The bind path never runs for a dormant tab (no claude process to
            // correlate), so this seed is the ONLY thing that marks a restored tab dormant on the strip.
            if (const auto s = _sessionRegistry->Get(spec.sessionId))
            {
                _SetTabAgentDot(tab, AgentStatusColorFor(s->state), !s->started && !s->external, spec.sessionId, AgentStateWord(s->state));
            }
            _RefreshTabFavoriteCrown(spec.sessionId); // FAVORITES.md: show the gold crown if this session is starred
            _RefreshTabTags(spec.sessionId); // bookmark tags: show the session's bookmark badges the instant its tab appears
            _RefreshTabNote(spec.sessionId); // SESSION_NOTES.md §4b: the note glyph after the title, the instant its tab appears (a reopened window's tabs included)
            _TrackSessionStarted(spec.sessionId); // Agentmaster (eager-init): flip SessionInfo::started true the instant this control initializes (focused tab => no half-hollow flash)
            // Agentmaster (MGR-K1): the tab is mapped and wired — tell a page launch which session it opened, or give a tab
            // this launch selected the Linked-Lenses sync the tab-switch funnel ran too early for. LAST, so the lens push
            // reads a finished tab (title pinned, dot seeded).
            _NoteLaunchedSessionTab(tab, spec.sessionId);
        }

        // [refork] = a restore that re-materialized a never-messaged fork from its source into the same
        // id (a source AND a target: effectiveForkFrom and forkIntoId); [fork] = a genuine new fork; else
        // resume/restore-fresh/spawn. The suffix names the source for both fork kinds (effectiveForkFrom).
        // A FRESH launch whose caller chose the id (presetSessionId — MESSAGING.md §21.17's new thread) has
        // a target but no source: it is a [spawn], with the chosen id noted at the end of the line. Until
        // 2026-10-18 the tag keyed on the target alone and logged it as a [refork], which reads as a restore
        // of a fork that never happened.
        const bool reforked = !forkIntoId.empty() && !effectiveForkFrom.empty();
        const bool idChosenByCaller = !forkIntoId.empty() && effectiveForkFrom.empty();
        const std::wstring tag = reforked ? L"[refork] " : (!forkFromId.empty() ? L"[fork] " : (wantResume ? L"[resume] " : (restored ? L"[restore-fresh] " : L"[spawn] ")));
        // PRESETS: name what the session runs on (never the key) — a preset id, or a plain model pick.
        std::wstring launchNote;
        if (compiledLaunch)
        {
            launchNote = compiledLaunch->presetId.empty() ? (L" model=" + compiledLaunch->model) : (L" preset=" + compiledLaunch->presetId + (compiledLaunch->model.empty() ? std::wstring{} : (L" model=" + compiledLaunch->model)));
        }
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      tag + spec.sessionId + (effectiveForkFrom.empty() ? L"" : (L" (forked from " + effectiveForkFrom + L")")) + L" \"" + ttl + L"\" cwd=" + dir + launchNote +
                                          (idChosenByCaller ? (restoreFresh ? L" (no transcript: a fresh conversation under the session's own id)" : L" (under the id its caller chose)") : L"") + L"\n");
        return tab;
    }

    // Agentmaster: on startup, load every persisted session into the registry as CLOSED
    // (live=false) — and do NOT auto-launch any of them. This is the deliberate reversal of the
    // old "close == reopen" auto-relaunch (Correctness Rule #6): the app opens to just the
    // Manager page, the prior fleet arrives closed (resumable), and the user re-opens what they
    // want from the Sessions browser (which resumes via `claude --resume`, transcript-gated, in
    // _RestoreArchivedSession). No tabs are created here, so there is nothing to lay out / yield
    // for — the body runs synchronously. (FAVORITES.md: there is no separate "Archived" view.)
    winrt::fire_and_forget TerminalPage::_RestoreClaudeSessions()
    {
        if (!_sessionRegistry)
        {
            co_return;
        }
        // M9: loading sessions.json is a PROCESS-once action (the registry is a shared
        // singleton), but election alone isn't enough — each window restores on its OWN thread, and the
        // _RestoreWindowTabs call right after this needs the fleet ALREADY in the registry to re-home its
        // tabs. So this is a true BARRIER: the loader holds restoreMutex across the whole LoadSessions +
        // Upsert pass; a concurrent window BLOCKS here until it finishes, then sees restored==true and
        // returns. Without it, the second window would skip its (not-yet-loaded) sessions and then flush
        // an empty record over its saved workspace.
        //
        // The block below MUST stay strictly synchronous (no co_await): a fire_and_forget can resume on a
        // different thread, and releasing a std::mutex on a thread other than the one that acquired it is
        // undefined. Keep the lock_guard's scope co_await-free.
        // Agentmaster (terminate-net): a throw in the load (sessions.json IO/parse, a bad_alloc on a
        // huge fleet) escaping this fire_and_forget would std::terminate the app AT STARTUP. Contain +
        // log; the lock_guard unwinds on this same thread (no co_await inside — the rule above), and
        // eng.restored stays false on a failed load so the next window's barrier pass retries.
        try
        {
            auto& eng = ::Agentmaster::SharedEngine();
            std::lock_guard<std::mutex> restoreGuard{ eng.restoreMutex };
            if (!eng.restored)
            {
                // Agentmaster (PERSISTENCE.md "Unreadable state files"): the startup read that tells "no sessions" from
                // "sessions.json could not be used". The second used to look exactly like the first — the 2026-10-26
                // report of a profile that looked "reset or deleted and recreated" after an install is that chain: an
                // empty fleet re-homes none of a reopened window's Claude tabs, the window is then Manager-only and
                // deletes its record, and the next registry save writes the empty fleet over sessions.json. So BEFORE
                // anything here changes the workspace, its files are copied into <profile>\recovery\<stamp> (with a
                // README saying how to put them back), and the load marked sessions.json for the state-file guard.
                auto load = ::Agentmaster::LoadSessionsForStartup();
                if (!load.usable)
                {
                    ::Agentmaster::PreserveWorkspaceForRecovery(load.problem); // logs [persist-guard] with the folder
                }
                // PERSISTENCE.md §16: every window's restore reads this after the barrier. A fleet that could not be used makes
                // them HOLD the refs of the sessions they do not know (ShouldHoldRestoreRef), so their records keep the
                // Claude tabs instead of saving each window without them — the recovery folder above is then a second
                // copy, not the only one.
                eng.startupFleetLoadUsable.store(load.usable);
                auto saved = std::move(load.sessions);
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[restore] " + std::to_wstring(saved.size()) + L" session(s) loaded as archived" +
                                                                (load.usable ? std::wstring{} : (L" (the saved fleet could not be used: " + load.problem + L")")) + L"\n");

                // SESSIONS_STORE.md §4.4: every Upsert below marks its record for the fleet store, and the scope holds the
                // commits until the loop ends — then the writer commits the whole restored fleet as ONE batch (the changed
                // rows only), where each restored session used to rewrite the whole of sessions.json (2,186 rewrites,
                // ~14 GB and 4.6 minutes on production's fleet, with a partial fleet on disk the whole time).
                ::Agentmaster::FleetBulkScope restoreBatch;
                for (auto& s : saved)
                {
                    if (s.id.empty() || s.workingDir.empty())
                    {
                        continue;
                    }
                    // Archived: present + restorable, but no live tab/claude. Reset the transient
                    // runtime fields (a fresh process has no live state) and keep the persisted queue +
                    // autorunner intact (Rule #6: restore == resume, never replay; Sent stays Sent).
                    s.live = false;
                    s.external = false;
                    // Agentmaster (crash/restore state fidelity — Rule #16): PRESERVE the persisted
                    // "needs you" triage state (WaitingForInput / NeedsApproval) instead of forcing Idle,
                    // so a crash (which persisted the LIVE state) doesn't drop "which sessions need me".
                    // In-flight/ended states normalize to Idle (RestoredSessionState). The card is not
                    // shown until re-homed (live=false here); the SessionScanner then refines it and the
                    // Waiting decay is read-gated (readUnixMs resets to 0 -> unread -> keeps waiting).
                    // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"): sessions.json holds the
                    // state the session had when the last run ENDED. Running / NeedsApproval / Error
                    // there means the run ended (a crash, or a close) while a turn was in flight — the
                    // 2026-10-09 incident (c47e90a2) is that fact being lost right here. Remember it
                    // BEFORE the normalization; the scanner joins it with the transcript tail and reads
                    // a turn that never finished as Error instead of a ready Idle.
                    // Agentmaster (PERSISTENCE.md §14 "A busy session no run started"): busy when Agentmaster last went down —
                    // by the saved state, or by the mark a run that never started this session saved for it (busyAtAppRestart:
                    // the normalization below makes the record Idle and the next write saves that Idle, so without the mark the
                    // SECOND start lost the fact — 2026-12-04's 12:58 and 13:16 swaps). Folded into the cut-off flag too, so
                    // the restore wake starts the tab and the scanner judges its tail exactly as at the first start.
                    // SessionRegistry::SetStarted(true) spends the mark.
                    s.busyAtAppRestart = ::Agentmaster::RestoredMidTurnFlag(s.state, s.busyAtAppRestart);
                    s.midTurnAtRestore = ::Agentmaster::RestoredMidTurnFlag(s.state, s.midTurnAtRestore || s.busyAtAppRestart);
                    s.state = ::Agentmaster::RestoredSessionState(s.state);
                    // The question-guard flag (persisted too) rides ONLY a preserved needs-you state:
                    // keep it for a WaitingForInput turn that ended on a question (so the Autorunner queue
                    // stays held across the crash and can't auto-answer it), drop it when the state
                    // normalized to Idle (a stale flag from an interrupted Running turn must not hold).
                    s.lastMessageWasQuestion = ::Agentmaster::RestoredQuestionFlag(s.state, s.lastMessageWasQuestion);
                    _sessionRegistry->Upsert(std::move(s));
                }
                eng.restored = true; // publish ONLY after the registry is fully populated (still under the lock)
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RestoreClaudeSessions");
        }
        co_return;
    }

    // Agentmaster: jump to (focus) a session's terminal tab. This is the Explorer Tree's /
    // Triage Board's "Activate" — it NEVER injects into the connection (Correctness Rule #2).
    // Local first: a session hosted in THIS window is a plain tab select. Hosted ELSEWHERE
    // (the board + the tree's GLOBAL scope show the whole fleet), fan out through the engine's
    // per-window activate sinks — the (single) window holding the tab selects it and brings
    // itself to the foreground. No host anywhere (archived / mid-bind) -> a no-op, as before.
    void TerminalPage::_ActivateClaudeSession(winrt::hstring sessionId)
    {
        const std::wstring id{ sessionId };
        // Nav audit: the user asked to jump to this session's live tab (board/tree double-click, tree
        // Enter, a "Jump to tab" menu, the Auto-Testing eye, or the Sessions page). `local` = the tab
        // is in THIS window; `fan-out` = it lives in another window, handed off via the engine sink.
        if (_FocusClaudeSessionTab(id, /*bringWindowToFront*/ false))
        {
            ::Agentmaster::LogNav(L"activate " + ::Agentmaster::ShortId(id) + L" (local)");
            return;
        }
        // Agentmaster (OBSERVER.md §21): a Claude Code background session that NO tab shows — its own card: the task a `/fork`
        // spun off, a `/bg` session nobody has open — is OPENED instead: a new tab in THIS window attaches to it. No window hosts
        // a tab for it, so the fan-out below would find none and the double-click did nothing (the user's report).
        if (_OpenBackgroundSessionTab(id))
        {
            ::Agentmaster::LogNav(L"activate " + ::Agentmaster::ShortId(id) + L" (a background session no tab showed: opened in a new tab here)");
            return;
        }
        ::Agentmaster::LogNav(L"activate " + ::Agentmaster::ShortId(id) + L" (fan-out to other windows)");
        ::Agentmaster::ActivateSessionInOtherWindows(id, _windowId);
    }

    // Agentmaster (OBSERVER.md §21): see TerminalPage.h.
    bool TerminalPage::_OpenBackgroundSessionTab(const std::wstring& sessionId)
    {
        if (!_sessionRegistry || sessionId.empty())
        {
            return false;
        }
        // The FULL record (Get, never a lean read): the launch below upserts this copy back, so a copy without its queue would
        // erase the session's queue.
        const auto info = _sessionRegistry->Get(sessionId);
        if (!info || !info->live || !info->bgDetached || info->kind != ::Agentmaster::AgentKind::Claude)
        {
            return false; // not a background session that no tab shows: the ordinary activation applies
        }
        // Where: right after the tab of the card this one sticks under (SIDE_PANEL.md §2p) when that tab is in THIS window — the
        // parent conversation's own tab, else the tab that now shows its lineage (the live session holding the parent's ConPTY:
        // a `/fork` moved the tab's conversation into a job under a new id). Else at the end of the strip.
        uint32_t insertAt = static_cast<uint32_t>(-1);
        if (!info->bgParentId.empty())
        {
            winrt::TerminalApp::Tab anchor{ nullptr };
            if (const auto pit = _claudeTabs.find(info->bgParentId); pit != _claudeTabs.end())
            {
                anchor = pit->second.get();
            }
            if (!anchor)
            {
                const std::wstring parentToken = _sessionRegistry->GetTabToken(info->bgParentId);
                if (!parentToken.empty())
                {
                    for (const auto& [sid, weakTab] : _claudeTabs)
                    {
                        if (::Agentmaster::TabTokenEq(_sessionRegistry->GetTabToken(sid), parentToken))
                        {
                            anchor = weakTab.get();
                            if (anchor)
                            {
                                break;
                            }
                        }
                    }
                }
            }
            if (anchor)
            {
                if (const auto index = _GetTabIndex(anchor))
                {
                    insertAt = *index + 1;
                }
            }
        }
        const std::wstring dir = !info->liveCwd.empty() ? info->liveCwd : info->workingDir;
        // A RESUME of the record: _LaunchClaudeSession's spec builder finds the live job (SetBackgroundJobLookup) and makes the
        // tab ATTACH (`claude attach <job>`); the record keeps its state, its queue and its title, and stops being detached. A
        // job that ended between the card's last survey and this click is resumed as an ordinary conversation instead.
        const auto tab = _LaunchClaudeSession(winrt::hstring{ dir }, winrt::hstring{ info->title }, *info, std::wstring{}, insertAt);
        if (!tab)
        {
            // Refused (no claude.exe, a preset that cannot launch, a pane that could not be made): the launch logged why.
            // Handled all the same — no other window could do better.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[bg] " + ::Agentmaster::ShortId(sessionId) + L" (background job " + info->bgJobId + L") could not be opened in a tab: the launch was refused (see the line above)\n");
            return true;
        }
        _FocusClaudeSessionTab(sessionId, /*bringWindowToFront*/ false);
        return true;
    }

    // Agentmaster (cross-window activate): select `sessionId`'s tab IN THIS WINDOW — the local
    // half of _ActivateClaudeSession and the receiving half of the engine's activate fan-out —
    // and make sure the tab strip shows it. With `bringWindowToFront` (a remote window asked us to
    // surface the session) also restore + foreground this window's HWND: the user's click happened
    // in ANOTHER window of THIS process, so the process holds foreground and SetForegroundWindow may
    // hand it over (the same restore/foreground/SwitchToThisWindow recipe ProcessInspect uses for
    // foreign windows).
    // Parameters:
    //   sessionId          - the managed session whose tab to select.
    //   bringWindowToFront - true when the request came from ANOTHER window (the activate fan-out or
    //                        a toast click): also restore + foreground this window.
    // Returns: false when this window doesn't host the session's tab (the caller then fans out);
    //   true once the tab is selected here.
    // Throws: only if a XAML selection call throws on a torn-down TabView (the caller's event context
    //   handles it like any other page call); the strip reveal itself never throws.
    bool TerminalPage::_FocusClaudeSessionTab(const std::wstring& sessionId, bool bringWindowToFront)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false;
        }
        if (const auto& item = tab.TabViewItem())
        {
            // Agentmaster (tab-strip reveal): selecting the tab that is ALREADY selected raises no
            // SelectionChanged, so the funnel's reveal (_UpdatedSelectedTab) never runs — a double-click,
            // Jump or toast click for the session you are already in used to leave its tab wherever the
            // strip had been scrolled to. Reveal it explicitly then (a no-op when it is wholly on screen).
            // A different tab needs nothing here: the selection change runs the funnel, which reveals it.
            const bool alreadySelected = (_tabView.SelectedItem() == item);
            // Agentmaster (the Agent Manager PAGE): the same no-SelectionChanged trap covers the page — the
            // Home button's jump back / a card double-click / a toast click for the tab MUX still holds
            // selected under the page would otherwise leave the page up. Switch explicitly then (a no-op off
            // the page).
            if (alreadySelected)
            {
                _LeaveManagerPageOntoSelectedTab(tab);
            }
            _tabView.SelectedItem(item);
            if (alreadySelected)
            {
                _RevealTabInStrip(tab, /*leaveFullyVisibleInPlace*/ true);
            }
        }
        if (bringWindowToFront && _hostingHwnd)
        {
            const HWND hwnd = *_hostingHwnd;
            if (::IsIconic(hwnd))
            {
                ::ShowWindow(hwnd, SW_RESTORE);
            }
            ::SetForegroundWindow(hwnd);
            if (::GetForegroundWindow() != hwnd)
            {
                ::SwitchToThisWindow(hwnd, TRUE); // belt-and-braces when the shell denies the hand-off
            }
        }
        return true;
    }

    // Agentmaster (Triage Board / Explorer-tree "Restart session"): restart a managed session's live
    // connection in place — local first (this window hosts the tab), else fan out to the hosting window.
    // Mirrors _ActivateClaudeSession's local-first-then-fan-out shape: the board's GLOBAL scope shows the
    // whole fleet, but the LIVE ConPTY pane lives in exactly ONE window, and restarting it touches that
    // window's TermControl, so it must run there.
    void TerminalPage::_RestartClaudeSession(winrt::hstring sessionId)
    {
        const std::wstring id{ sessionId };
        // Nav audit BEGIN: the user asked to RESTART this session (tab/overlay menu) — relaunch its claude
        // on the same conversation. Restart rebuilds the ConPTY (a crash-prone seam — _restartPaneConnection
        // has AV'd before), so log BEFORE the work: a restart-begin with no restart-done pinpoints a crash
        // mid-rebuild. The downstream [restart]/[restart-blocked] carry the mechanism.
        ::Agentmaster::LogNav(L"restart-begin " + ::Agentmaster::ShortId(id));
        if (_RestartClaudeSessionLocal(id, ::Agentmaster::RestartTurnChoice::Ask))
        {
            ::Agentmaster::LogNav(L"restart-done " + ::Agentmaster::ShortId(id) + L" (local)");
            return;
        }
        // Agentmaster (HOOKS.md "Interrupted turns"): a turn the user interrupted is asked about HERE, in the window the user
        // clicked in — not in the hosting window, which may be behind this one — and the hand-off carries the answer.
        if (auto question = _UninterruptQuestionFor(id))
        {
            ::Agentmaster::LogNav(L"restart-done " + ::Agentmaster::ShortId(id) + L" (asked here: the turn the user interrupted; the hosting window restarts with the answer)");
            _AskUninterruptThenFanOut(std::move(*question));
            return;
        }
        // ...and so is the third question (2026-11-06): a turn the restarted claude would continue by itself — "Restart
        // interrupted" or "Restart uninterrupted" — asked only when the user interrupted nothing (the first question above).
        if (auto question = _RestartTurnQuestionFor(id))
        {
            ::Agentmaster::LogNav(L"restart-done " + ::Agentmaster::ShortId(id) + L" (asked here: the turn would go on after the restart; the hosting window restarts with the answer)");
            _AskRestartTurnThenFanOut(std::move(*question));
            return;
        }
        // Not hosted here -> hand the restart to the window that owns the tab; that window's own
        // _RestartClaudeSessionLocal does the rebuild. So "fan-out" is the HANDOFF, not the completion —
        // the receiving window's mechanism tags carry the rest.
        ::Agentmaster::LogNav(L"restart-done " + ::Agentmaster::ShortId(id) + L" (fan-out to other windows)");
        ::Agentmaster::RestartSessionInOtherWindows(id, _windowId, ::Agentmaster::RestartTurnChoice::KeepInterrupted);
    }

    // Agentmaster (cross-window restart): restart `sessionId`'s tab IN THIS WINDOW — the local half of
    // _RestartClaudeSession and the receiving half of the engine's restart fan-out. Returns false when
    // this window doesn't host the session's tab (the caller then fans out). Reuses the SAME entry the WT
    // tab menu's "Restart session" uses (_restartPaneConnection): the NotConnected guard (never restart a
    // never-activated restored tab -> AV) + _RestartManagedSession (rebuild from the CURRENT conversation,
    // re-point the injector). Acts on the tab's ACTIVE pane, exactly like the tab menu — a managed session
    // is normally single-pane; returns true whenever the tab is found here so a hosted session never fans
    // out to other windows.
    // turnChoice (HOOKS.md "Interrupted turns"): Ask takes the tab menu's own path (_restartPaneConnection asks, in THIS window,
    // about a turn the user interrupted or about a turn the restarted claude would continue by itself); an answer another window
    // or the Telegram bot already got (KeepInterrupted, Uninterrupt, StopContinuedTurn, LetTurnContinue) restarts with it
    // directly.
    bool TerminalPage::_RestartClaudeSessionLocal(const std::wstring& sessionId, ::Agentmaster::RestartTurnChoice turnChoice)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false; // not hosted here -> the caller fans out to the other windows
        }
        if (const auto tabImpl = _GetTabImpl(tab))
        {
            if (const auto content = tabImpl->GetActiveContent().try_as<TerminalApp::TerminalPaneContent>())
            {
                if (turnChoice == ::Agentmaster::RestartTurnChoice::Ask)
                {
                    _restartPaneConnection(content, nullptr);
                }
                else
                {
                    _RestartPaneWithTurnChoice(content, turnChoice);
                }
            }
        }
        return true;
    }

    // Agentmaster: close a session (the Manager's "Close" / tree Del / Auto-Testing "Close"). It
    // routes through the SAME tab-close seam as clicking the tab's X, so the one Close confirm +
    // archive (keep-the-record) bookkeeping (in _HandleCloseTabRequested -> _ArchiveAndCloseClaudeTab)
    // applies uniformly. The session record is KEPT (live=false) so it persists and lists in the
    // Sessions browser, resumable (FAVORITES.md: always archive, never delete).
    void TerminalPage::_ArchiveClaudeSession(winrt::hstring sessionId)
    {
        const std::wstring id{ sessionId };
        const auto it = _claudeTabs.find(id);
        if (const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr)
        {
            _HandleCloseTabRequested(tab); // -> archive confirm + bookkeeping + close
            return;
        }
        // No live tab in THIS window. The no-tab branch can't actually SHUT DOWN the claude (we don't
        // host its ConPTY), so it must NOT fake an archive on a still-running session (lifecycle gap
        // #2): setting live=false on a claude that's still alive is reverted to live=true by the next
        // Fleet Observer survey (ObserveClaude, Rule #7 — an observed claude is running), bouncing the
        // card back onto the board ~2s later. That alive-but-no-local-tab case is an OURS claude the
        // observer carded a tick before its bind completed, or one hosted by ANOTHER window (the board
        // shows the whole fleet, but per-window actions are local — like Activate). Leave such a
        // session Open: it gets archived from the window that hosts it, or once it binds here the first
        // branch above closes its tab for real. Only a session whose claude has actually EXITED archives
        // here — the legitimate "already closed" cleanup; its process is gone, so nothing revives it.
        if (_sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(id); info && info->pid != 0 && ::Agentmaster::ProcessAlive(info->pid))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[archive] " + id + L" not archived here \x2014 claude pid=" + std::to_wstring(info->pid) + L" still alive, not hosted in this window\n");
                return;
            }
            // Agentmaster (A CLOSE ANSWERS "WAITING FOR YOU"): the user's Close of an exited session lands a Waiting-for-you
            // record in Idle too (DemoteWaitingOnClose), in the same mutation as the archive. Only that move is logged: this
            // branch never logged the archive itself, and a Close of a session that was not waiting changes nothing new.
            bool leftWaiting = false;
            _sessionRegistry->Update(id, [&leftWaiting](::Agentmaster::SessionInfo& s) {
                s.live = false;
                leftWaiting = ::Agentmaster::DemoteWaitingOnClose(s);
                // MESSAGING.md §21.57.8: the USER's close also makes the phone's waiting messages LEFT OVER (runner prompts from
                // now on), in the same mutation, so one notify carries the close, the state and the queue.
                ::Agentmaster::MarkRemotePromptsLeftOver(s.queue);
            });
            _sessionRegistry->SetInjector(id, nullptr);
            _sessionRegistry->SetPromptSubmitter(id, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(id, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: critical — the changed records committed now, never the whole fleet
            if (leftWaiting)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[archive] " + id + L" in place, no tab (waiting for you -> idle)\n");
            }
        }
    }

    // Agentmaster ("Close ▸ Of Same Folder" / "Other of Same Folder" — the SINGLE confirm+close entry):
    // show ONE confirm LISTING the tab titles, then close the batch. BOTH surfaces that offer folder
    // close route through here so they can never drift — the Manager board/tree menu (via
    // _closeFolderHandler) AND the WT tab-strip "Close ▸" submenu (via its CloseSessionsOfSameFolder…
    // events). Enumerate the fleet's LIVE sessions whose EFFECTIVE work dir matches `folder`, skipping
    // `excludeId` ("Other …" keeps the clicked session open), show the dialog via the window's presenter
    // (agentmaster-dark, exactly like _RemoveTabs / _ArchiveAndCloseClaudeTab), and on accept hand off to
    // _CloseClaudeSessionsInFolder (the cross-window batch). A safe_void_coroutine (terminate-net) since
    // both callers invoke it fire-and-forget and it co_awaits the dialog.
    safe_void_coroutine TerminalPage::_ConfirmAndCloseClaudeSessionsInFolder(winrt::hstring folder, winrt::hstring excludeId)
    {
        const std::wstring dir{ folder };
        const std::wstring exclude{ excludeId };
        if (dir.empty() || !_sessionRegistry)
        {
            co_return;
        }
        // Collapse a (possibly multi-line) title to one row for the bulleted list — the page can't reach
        // the content-TU-local OneLine, so this small inline twin does the same CR/LF/TAB -> space fold.
        const auto oneLine = [](const std::wstring& s) {
            std::wstring out;
            out.reserve(s.size());
            bool pendingSpace = false;
            for (const wchar_t c : s)
            {
                if (c == L'\r' || c == L'\n' || c == L'\t')
                {
                    pendingSpace = !out.empty();
                    continue;
                }
                if (pendingSpace)
                {
                    out.push_back(L' ');
                    pendingSpace = false;
                }
                out.push_back(c);
            }
            return out;
        };
        // Build the title list from a SNAPSHOT (match by the canonical dir key; skip excludeId) — the SAME
        // set _CloseClaudeSessionsInFolder will act on (both use NormDirKey(EffectiveWorkingDir)).
        const std::wstring dirKey = ::Agentmaster::NormDirKey(dir);
        std::vector<std::wstring> titles;
        for (const auto& s : _sessionRegistry->Snapshot())
        {
            if (s.live && s.id != exclude && ::Agentmaster::NormDirKey(::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, s)) == dirKey)
            {
                titles.push_back(s.title.empty() ? std::wstring{ L"(untitled)" } : s.title);
            }
        }
        if (titles.empty())
        {
            co_return; // nothing (else) live in this folder right now (e.g. "Other" when this is the only one) — no dialog, no-op
        }

        const bool others = !exclude.empty();
        // Body: the folder + a bulleted list of the tab titles (single-lined; capped so a huge folder
        // can't overflow the dialog — the remainder summarized).
        constexpr size_t kMaxListed = 20;
        std::wstring body = (others ? L"These OTHER open sessions in\n" : L"These open sessions in\n") + dir + L"\nwill be closed:\n";
        const size_t shown = (std::min)(titles.size(), kMaxListed);
        for (size_t i = 0; i < shown; ++i)
        {
            body += L"\n \x2022 " + oneLine(titles[i]); // • <title>
        }
        if (titles.size() > shown)
        {
            body += L"\n \x2026 and " + std::to_wstring(titles.size() - shown) + L" more";
        }
        body += L"\n\nEach stays in the Sessions browser \x2014 resume any of them anytime (nothing on disk is deleted).";

        const std::wstring countWord = std::to_wstring(titles.size()) + (others ? L" other" : L"");
        const std::wstring titleStr = L"Close " + countWord + (titles.size() == 1 ? L" session in this folder?" : L" sessions in this folder?");

        const auto weak = get_weak();
        // Confirm via the window's shared presenter (like every other close confirm). No presenter (rare —
        // mid-teardown) => close anyway; it's non-destructive (always archives), so don't strand it.
        if (const auto presenter{ _dialogPresenter.get() })
        {
            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(winrt::hstring{ titleStr }));
            dialog.Content(winrt::box_value(winrt::hstring{ body }));
            dialog.PrimaryButtonText(L"Close All");
            dialog.CloseButtonText(L"Cancel");
            dialog.DefaultButton(ContentDialogButton::Close); // safe default = Cancel
            const auto result = co_await presenter.ShowDialog(dialog);
            const auto strong = weak.get(); // ShowDialog awaits; re-acquire before touching state
            if (!strong)
            {
                co_return;
            }
            if (result != ContentDialogResult::Primary)
            {
                ::Agentmaster::LogNav(L"close-folder cancelled dir=" + dir + (exclude.empty() ? std::wstring{} : (L" except=" + ::Agentmaster::ShortId(exclude))));
                co_return; // Cancel / dismiss -> close nothing
            }
            // Close THROUGH `strong` (still in scope) — a member coroutine holds NO strong ref to `this`,
            // so if the dialog await outlived every other ref, letting `strong` drop before the call would
            // run ~TerminalPage right here and the close would be a use-after-free (the fire_and_forget
            // teardown class — see Gotchas). Holding it across the call is the fix.
            strong->_CloseClaudeSessionsInFolder(folder, excludeId);
            co_return;
        }
        // No presenter (rare — mid-teardown): no co_await happened, so `this` is alive; close directly.
        _CloseClaudeSessionsInFolder(folder, excludeId);
    }

    // Agentmaster ("Close ▸ Of Same Folder" / "Other of Same Folder" — the batch close, no confirm):
    // close EVERY live managed session whose EFFECTIVE work dir (EffectiveWorkingDir — the inferred dir
    // while the session infers, else the launch cwd — the SAME key the Explorer Tree groups by and the
    // board bands paint) matches `folder`, skipping `excludeId`. _ConfirmAndCloseClaudeSessionsInFolder
    // already showed the ONE confirm listing the titles, so this just DOES the batch. Cross-window: a
    // session's live tab lives in exactly one window — the ones THIS window hosts are archived+closed
    // directly (skip-confirm), the rest are fanned out to their hosting window (CloseSessionInOtherWindows),
    // which closes them the same way. A session whose claude has EXITED but still reads live (no host
    // anywhere) is archived in place, mirroring _ArchiveClaudeSession's dead branch; an alive-but-not-
    // hosted-here session (bound in another window, or mid-bind) is left to its owner — the same
    // conservative guard as the single Close (never fake-archive a still-running claude — Rule #7).
    void TerminalPage::_CloseClaudeSessionsInFolder(winrt::hstring folder, winrt::hstring excludeId)
    {
        const std::wstring dir{ folder };
        const std::wstring exclude{ excludeId }; // "Other of Same Folder" passes the clicked session so it stays open
        if (dir.empty() || !_sessionRegistry)
        {
            return;
        }
        // Collect the target ids from a SNAPSHOT first — closing mutates _claudeTabs AND the registry,
        // so never iterate either live container while closing. Match by the CANONICAL dir key
        // (NormDirKey — case/slash/trailing-normalized), the page-side equivalent of the content's PathEq
        // (which is content-TU-local), over the SAME EffectiveWorkingDir the content used to build the
        // list, and skip `exclude` (empty for "Of Same Folder").
        const std::wstring dirKey = ::Agentmaster::NormDirKey(dir);
        std::vector<std::wstring> targets;
        for (const auto& s : _sessionRegistry->Snapshot())
        {
            if (s.live && s.id != exclude && ::Agentmaster::NormDirKey(::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, s)) == dirKey)
            {
                targets.push_back(s.id);
            }
        }
        ::Agentmaster::LogNav(L"close-folder begin dir=" + dir + (exclude.empty() ? std::wstring{} : (L" except=" + ::Agentmaster::ShortId(exclude))) + L" sessions=" + std::to_wstring(targets.size()));
        for (const auto& id : targets)
        {
            const auto it = _claudeTabs.find(id);
            if (const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr)
            {
                // Hosted here — archive + close, skip-confirm (the folder dialog already ran). With
                // skipConfirm the coroutine runs synchronously (no suspension point), so this loops
                // sequentially like the per-tab close in _ArchiveClaudeSession — safe against the
                // _claudeTabs mutation each close triggers (we iterate the snapshot `targets`, not the map).
                _ArchiveAndCloseClaudeTab(tab, id, /*skipConfirm*/ true);
                continue;
            }
            // Not hosted here. A still-RUNNING claude hosted in ANOTHER window is closed there (its sink
            // skips its own confirm); an EXITED session (its process gone) is archived in place — the same
            // dead-branch cleanup _ArchiveClaudeSession does. An alive-but-unhosted session (mid-bind /
            // just carded) is left open, exactly as the single Close leaves it.
            if (const auto info = _sessionRegistry->Get(id); info && info->pid != 0 && ::Agentmaster::ProcessAlive(info->pid))
            {
                ::Agentmaster::CloseSessionInOtherWindows(id, _windowId);
                continue;
            }
            // Agentmaster (A CLOSE ANSWERS "WAITING FOR YOU"): the folder close is the user's Close too — a Waiting-for-you
            // record lands in Idle in the same mutation as the archive (DemoteWaitingOnClose; only that move is logged).
            bool leftWaiting = false;
            _sessionRegistry->Update(id, [&leftWaiting](::Agentmaster::SessionInfo& s) {
                s.live = false;
                leftWaiting = ::Agentmaster::DemoteWaitingOnClose(s);
                // MESSAGING.md §21.57.8: the USER's close also makes the phone's waiting messages LEFT OVER (runner prompts from
                // now on), in the same mutation, so one notify carries the close, the state and the queue.
                ::Agentmaster::MarkRemotePromptsLeftOver(s.queue);
            });
            _sessionRegistry->SetInjector(id, nullptr);
            _sessionRegistry->SetPromptSubmitter(id, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(id, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: critical — the changed records committed now, never the whole fleet
            if (leftWaiting)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[archive] " + id + L" in place, no tab (folder close; waiting for you -> idle)\n");
            }
        }
        ::Agentmaster::LogNav(L"close-folder done dir=" + dir);
    }

    // Agentmaster (cross-window folder-close): close `sessionId`'s tab IN THIS WINDOW (skip-confirm) —
    // the receiving half of the close-session sink. Returns false when this window doesn't host the tab
    // (the fan-out simply misses here). The initiating window's one dialog already confirmed the batch,
    // so this never re-prompts.
    bool TerminalPage::_CloseClaudeSessionLocal(const std::wstring& sessionId)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false;
        }
        _ArchiveAndCloseClaudeTab(tab, sessionId, /*skipConfirm*/ true);
        return true;
    }

    // Agentmaster (FAVORITES.md — INTERNAL record-drop): drop a managed record from the registry +
    // persist, clear this window's per-session maps, and strip the id from SAVED (non-live) window
    // records so a reopen can't resurrect it. The conversation .jsonl on disk is deliberately KEPT
    // (it still appears in the Sessions browser and can be reopened from there). With the "always
    // archive, never delete" model there is NO user-facing Delete — Close keeps the record (the
    // Sessions browser is the sole history). This seam survives only for the resume-fresh stale-drop
    // (a session whose transcript is gone, replaced by a fresh launch — see _RestoreArchivedSession),
    // so it deliberately does NOT auto-hide the id (hiding a vanished session is pointless, and a
    // Closed session must stay visible in Sessions).
    void TerminalPage::_RemoveSessionRecord(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return;
        }
        if (_sessionRegistry)
        {
            _sessionRegistry->Remove(sessionId); // erases the record + its injector (releases the connection) + notifies
            ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: critical — the changed records committed now, never the whole fleet
        }
        _claudeTabs.erase(sessionId);
        _claudeOverlays.erase(sessionId); // drop the per-tab overlay (detaches its registry observer)
        _deferredOverlays.erase(sessionId); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
        _StripSessionFromSavedWindows(sessionId);
        _RenderSessionsTable(); // refresh the Sessions page if it happens to be open (guarded no-op otherwise)
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[remove-record] " + sessionId + L"\n");
    }

    // Agentmaster: strip a removed session's tab refs from SAVED (non-live) window records, so reopening
    // such a window can't resurrect the deleted session. Only RecoverableWindows() (records minus the
    // live set) is touched: a LIVE window re-captures its OWN record on the next autosave (the removed
    // session's tab is closed, so it's naturally excluded) — rewriting its on-disk record here would
    // clobber its freshest geometry/lens. (A dangling ref left behind is already harmless —
    // _RestoreWindowTabs skips a ref whose registry record is gone — this just keeps the Archive page's
    // saved-window composition honest and the reopen tidy.) Best-effort; never throws into the caller.
    void TerminalPage::_StripSessionFromSavedWindows(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return;
        }
        try
        {
            for (const auto& rw : ::Agentmaster::RecoverableWindows())
            {
                ::Agentmaster::WindowRecord rec = rw.record;
                bool changed = false;
                const auto before = rec.tabs.size();
                rec.tabs.erase(std::remove_if(rec.tabs.begin(), rec.tabs.end(),
                                              [&sessionId](const ::Agentmaster::TabEntry& t) { return t.sessionId == sessionId; }),
                               rec.tabs.end());
                if (rec.tabs.size() != before)
                {
                    changed = true;
                }
                if (rec.selectedSessionId == sessionId)
                {
                    rec.selectedSessionId.clear();
                    changed = true;
                }
                if (changed)
                {
                    ::Agentmaster::SaveWindowRecord(rec);
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"remove session from window records");
        }
    }

    // Agentmaster (permanent remove — record-only): the UI seam routed from the Manager's "Delete
    // permanently" menus (which confirm first) and the Archive page's trash. If a live tab hosts the
    // session in THIS window, tear it down (the record drop releases the injector/connection, then
    // close the tab); a session still RUNNING but hosted in ANOTHER window is refused (the Fleet
    // Observer would re-create it next survey — Rule #7); an archived/exited session is simply removed.
    void TerminalPage::_DeleteClaudeSession(winrt::hstring sessionId)
    {
        const std::wstring id{ sessionId };
        if (id.empty() || !_sessionRegistry)
        {
            return;
        }
        TerminalApp::Tab liveTab{ nullptr };
        if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
        {
            liveTab = it->second.get();
        }
        if (!liveTab)
        {
            if (const auto info = _sessionRegistry->Get(id); info && info->pid != 0 && ::Agentmaster::ProcessAlive(info->pid))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[delete] " + id + L" not removed here \x2014 claude pid=" + std::to_wstring(info->pid) + L" still alive, not hosted in this window\n");
                return;
            }
        }
        _RemoveSessionRecord(id);
        if (liveTab)
        {
            liveTab.Close(); // -> Closed -> _RemoveTab (tab.Shutdown disconnects -> claude.exe exits)
        }
    }

    // Agentmaster: the shared CLOSE seam (FAVORITES.md) — confirm (unless suppressed), keep the
    // record + archive bookkeeping, then close the tab. KEEPING the registry record (live=false) is
    // what makes Close non-destructive: the session persists and lists in the Sessions browser,
    // resumable anytime. "Always archive, never delete" — there is no Delete branch here anymore;
    // the Claude transcript on disk is never touched either.
    winrt::Windows::Foundation::IAsyncAction TerminalPage::_ArchiveAndCloseClaudeTab(TerminalApp::Tab tab, std::wstring sessionId, bool skipConfirm)
    {
        // Consequence confirm (a buttons-only ContentDialog -> XAML-Islands-safe). Gated by the
        // cog's confirmBeforeKill (relabeled "confirm before archiving"); skipConfirm is set when
        // an aggregate confirmation already ran (e.g. close-other-tabs).
        if (_appSettings.confirmBeforeKill && !skipConfirm)
        {
            if (const auto presenter{ _dialogPresenter.get() })
            {
                std::wstring title;
                if (_sessionRegistry)
                {
                    if (const auto s = _sessionRegistry->Get(sessionId))
                    {
                        title = s->title;
                    }
                }
                // FAVORITES.md: is this session ALREADY starred? Drives the Secondary button's sense
                // below (Favorite & Close vs Unfavorite & Close). The star lives in the durable
                // SessionStore, not the registry SessionInfo, so read it directly.
                const bool alreadyFavorite = ::Agentmaster::IsSessionFavorite(sessionId);
                ContentDialog dialog;
                dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
                dialog.Title(winrt::box_value(L"Close session?"));
                // FAVORITES.md: Close is the ONE verb — it shuts the session down but KEEPS the record
                // (always archived), so it stays in the Sessions browser, resumable anytime. Nothing is
                // deleted; there is no Delete option. (Star it in Sessions to keep it in your favorites.)
                dialog.Content(winrt::box_value(title.empty() ?
                                                    winrt::hstring{ L"Closing shuts the session down. It stays in Sessions — resume it anytime, and star it there to keep it in your favorites." } :
                                                    winrt::hstring{ L"“" + title + L"” — closing shuts it down. It stays in Sessions — resume it anytime, and star it there to keep it in your favorites." }));
                dialog.PrimaryButtonText(L"Close");
                // FAVORITES.md: the Secondary button FLIPS sense on alreadyFavorite — "★ Favorite & Close"
                // (star, then archive) when unstarred, vs "☆ Unfavorite & Close" when it's ALREADY a
                // favorite. The hollow ☆ is the anti-star (the SAME unfavorited glyph the Sessions page's
                // ★ column uses), so the gesture clearly reads as REMOVING the star rather than re-applying
                // it (re-favoriting an already-favorite session would be a no-op).
                dialog.SecondaryButtonText(alreadyFavorite ? L"☆ Unfavorite & Close" : L"★ Favorite & Close");
                dialog.CloseButtonText(L"Cancel");
                dialog.DefaultButton(ContentDialogButton::Close); // safe default = Cancel (the Close button)

                const auto weak = get_weak();
                const auto result = co_await presenter.ShowDialog(dialog);
                const auto strong = weak.get(); // ShowDialog awaits; re-acquire before touching state
                if (!strong)
                {
                    co_return;
                }
                if (result == ContentDialogResult::None)
                {
                    ::Agentmaster::LogNav(L"close-cancelled " + ::Agentmaster::ShortId(sessionId)); // asked, declined — the session stays Open
                    co_return; // Cancel / dismiss -> leave the session Open
                }
                if (result == ContentDialogResult::Secondary)
                {
                    // The Secondary gesture TOGGLES the durable star (SessionStore key) BEFORE archiving:
                    // an unfavorited session is starred ("★ Favorite & Close") so it's findable via the
                    // Sessions page's ★ column / [ ] Favorite filter; an already-favorite one is UN-starred
                    // ("☆ Unfavorite & Close"). Either way we then fall through to the archive below.
                    ::Agentmaster::SetSessionFavorite(sessionId, !alreadyFavorite);
                    // Nav audit: the dialog's star flip (otherwise invisible — the `favorite` LogNav lives
                    // on the Sessions-page toggle seam, not this direct SetSessionFavorite).
                    ::Agentmaster::LogNav(L"close-confirm " + ::Agentmaster::ShortId(sessionId) + (alreadyFavorite ? L" (unfavorite & close)" : L" (favorite & close)"));
                }
                // Primary (Close) or Secondary (Favorite/Unfavorite & Close) -> fall through to the
                // archive (keep-the-record) bookkeeping below.
            }
            // No presenter to confirm with -> close anyway (it's non-destructive; don't strand the close).
        }

        // Archive bookkeeping: KEEP the record, flip it to Archived, unbind stdin, persist, and
        // drop the sessionId -> tab mapping (so the close below is a plain teardown).
        // Agentmaster (A CLOSE ANSWERS "WAITING FOR YOU" — AGENT_MANAGER.md "Closing sessions"): the same mutation lands a
        // Waiting-for-you session in Idle (DemoteWaitingOnClose), so ONE notify tells every observer — the Telegram bot's
        // topic sync included (MESSAGING.md §21.45) — that the session closed and is Idle, and the save below persists Idle.
        bool leftWaiting = false;
        if (_sessionRegistry)
        {
            _sessionRegistry->Update(sessionId, [&leftWaiting](::Agentmaster::SessionInfo& s) {
                s.live = false;
                leftWaiting = ::Agentmaster::DemoteWaitingOnClose(s);
                // MESSAGING.md §21.57.8: the USER's close also makes the phone's waiting messages LEFT OVER (runner prompts from
                // now on), in the same mutation, so one notify carries the close, the state and the queue.
                ::Agentmaster::MarkRemotePromptsLeftOver(s.queue);
            });
            _sessionRegistry->SetInjector(sessionId, nullptr);
            _sessionRegistry->SetPromptSubmitter(sessionId, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(sessionId, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: critical — the changed records committed now, never the whole fleet
        }
        _claudeTabs.erase(sessionId);
        _claudeOverlays.erase(sessionId); // drop the per-tab overlay (detaches its registry observer)
        _deferredOverlays.erase(sessionId); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
        // Nav audit BEGIN (the user closed this tab) beside the [archive] mechanism line. Close always
        // archives — the record stays resumable from Sessions; nothing on disk is deleted. Logged BEFORE
        // tab.Close() tears down the ConPTY (claude.exe exits), so a close-begin with no close-done flags a
        // crash during teardown.
        ::Agentmaster::LogNav(L"close-begin " + ::Agentmaster::ShortId(sessionId) + L" (archived, resumable)");
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[archive] " + sessionId + (leftWaiting ? L" (waiting for you -> idle)" : L"") + L"\n");

        tab.Close(); // -> Closed -> _RemoveTab (tab.Shutdown disconnects -> claude.exe exits)
        ::Agentmaster::LogNav(L"close-done " + ::Agentmaster::ShortId(sessionId));
        co_return;
    }

    // Agentmaster (lifecycle gap #1): archive THIS window's live Claude sessions as the window tears
    // down. Closing a window (chrome ✕ / Alt+F4 / closeWindow action / quit) destroys its tabs but —
    // unlike the per-tab X — runs NO archive bookkeeping. Without this the sessions linger live=true
    // in the SHARED registry as phantom cards on every OTHER window's Triage Board (Activate is a
    // no-op; the claude is already gone), and worse: each session's injector lambda holds a STRONG
    // ref to its ConptyConnection, so the connection never releases and claude.exe is orphaned past
    // the window. Mirror _ArchiveAndCloseClaudeTab's bookkeeping for every hosted session — minus the
    // confirm dialog and tab.Close() (the tabs go with the window): flip live=false, clear the
    // injector (releases the connection -> claude.exe exits), drop the per-window maps, persist once.
    // Called from the deterministic close seam (CloseWindow, after the confirm) for IMMEDIATE phantom
    // clearing, and again from ~TerminalPage as the catch-all for quit / any other teardown path.
    // Idempotent: the second call finds _claudeTabs already cleared and no-ops; sessions archived
    // earlier via tab-X are already gone from _claudeTabs, so they aren't touched. The shared registry
    // outlives every window (held by SharedEngine), so this stays valid in the destructor.
    void TerminalPage::_ArchiveWindowSessionsOnTeardown()
    {
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            return;
        }
        // Iterate-then-clear (never erase a node mid-iteration): `id` is a ref into the map node, used
        // only inside the loop body; the whole map is cleared AFTER the loop.
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            // "Is this session still mine?" A Claude tab/pane that moved to ANOTHER window (a cross-
            // window tear-out / move that didn't synchronously evict — or the eventual-consistency
            // backstop to the eviction hooks _DetachClaudeTab/PaneForMove) is ALIVE there. The Fleet
            // Observer re-attributes such a session to its new host window (ownerWindowId, roster-derived
            // — ProcessObserver), and the registry never clobbers a known owner with empty. So a non-empty
            // owner that isn't us means the session is hosted in a DIFFERENT window: archiving it here
            // would flip it live=false + clear the injector of a session in active use elsewhere (and,
            // since the injector lambda holds the only strong ref, could tear down its connection). Skip
            // it — leave it live + bound. (Empty ownerWindowId = ours / not-yet-correlated, e.g. a just-
            // launched session before the first observer tick -> archive normally; a session we genuinely
            // host reads ownerWindowId == _windowId by teardown.)
            if (const auto s = _sessionRegistry->Get(id); s && !s->ownerWindowId.empty() && s->ownerWindowId != _windowId)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[teardown-archive] skip " + id + L" (now hosted by window " + s->ownerWindowId + L")\n");
                continue;
            }
            _sessionRegistry->Update(id, [](::Agentmaster::SessionInfo& s) {
                s.live = false;
            });
            _sessionRegistry->SetInjector(id, nullptr);
            _sessionRegistry->SetPromptSubmitter(id, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(id, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[teardown-archive] " + id + L"\n");
        }
        _claudeTabs.clear();
        _claudeOverlays.clear(); // releases the overlays' com_ptrs (detaches their registry observers)
        _deferredOverlays.clear(); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
        ::Agentmaster::PersistFleetNow(); // SESSIONS_STORE.md §4.4: critical — the changed records committed now, never the whole fleet
    }

    // Agentmaster (FAVORITES.md §4a): would SELECTING `tab` start a process that isn't running yet?
    // In Agentmaster selection is not neutral. A window-restored tab's control initializes, and so
    // Start()s its connection (spawning pwsh + claude.exe), on its FIRST layout, which happens the
    // moment the tab is shown. A Deactivated tab is in that very state (Deactivate puts a never-
    // initialized control on a never-started resume connection in its pane), and an initialized control
    // parked on a never-started connection would be started by the selection funnel's
    // _WakeDeactivatedTab belt. All these shapes read
    // ConnectionState::NotConnected, so that one test covers every pane that would start. EVERY pane
    // is checked, not just the active one: showing a split tab lays out all of its panes.
    //
    // Parameters:
    //   tab - the candidate tab (any kind; null is tolerated).
    // Returns: true when at least one terminal pane is NotConnected. False for a null tab, a
    //   non-terminal tab (Settings), or when every pane is already Connecting /
    //   Connected / Closed / Failed (a pane with no connection reads Closed — ControlCore's null rule).
    // Never throws: a failed read is logged (Rule #18) and answers false. That can only make the
    //   caller keep upstream's pick (wake the neighbor, the old behavior), never pick an unsafe tab.
    bool TerminalPage::_TabSelectionWouldStartProcess(const TerminalApp::Tab& tab)
    {
        try
        {
            const auto tabImpl = _GetTabImpl(tab);
            const auto root = tabImpl ? tabImpl->GetRootPane() : nullptr;
            if (!root)
            {
                return false; // null / foreign / already shut down — nothing it could start
            }
            bool wouldStart = false;
            root->WalkTree([&](const auto& pane) {
                if (wouldStart)
                {
                    return; // one dormant pane settles it; the rest of the walk is moot
                }
                // A split (parent) pane carries no content, and a non-terminal leaf (Settings) has no
                // connection that selection could start.
                TerminalApp::TerminalPaneContent terminal{ nullptr };
                if (const auto content = pane->GetContent())
                {
                    terminal = content.try_as<TerminalApp::TerminalPaneContent>();
                }
                if (!terminal)
                {
                    return;
                }
                if (const auto control = terminal.GetTermControl();
                    control && control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
                {
                    wouldStart = true;
                }
            });
            return wouldStart;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_TabSelectionWouldStartProcess");
        }
        return false;
    }

    // Agentmaster (FAVORITES.md §4a — "closing a tab never wakes a dormant one"): picks the tab
    // _RemoveTab focuses after the FOCUSED tab was closed. Upstream hands focus to the tab that slid
    // into the closed slot (in-order mode) or to the MRU head. In an Agentmaster strip that successor
    // is usually a window-restored DORMANT tab, and its claude.exe spawns the moment it is shown. So
    // closing one session used to START another: the closed tab's claude.exe exited ~1-2 s after the
    // close while the neighbor's spawned ~0.4 s after it, and Task Manager's claude.exe count never
    // dropped ("its claude.exe is not closed", 2026-09-25). This gathers the strip facts and asks the
    // pure PickCloseSuccessorIndex (AgentMaster/TabCloseSuccessor.h) for a successor whose selection
    // starts nothing. Upstream's pick is kept verbatim whenever it is already safe.
    //
    // Parameters:
    //   preferred  - upstream's successor (the MRU head, or the tab now sitting in the closed slot).
    //   closedSlot - the closed tab's FORMER index in _tabs (the removal has already happened).
    //   mruMode    - the user's tabSwitcherMode is MostRecentlyUsed (selects the fallback order).
    // Returns: the tab to select. That is `preferred` itself when selecting it starts nothing, when it
    //   is null, or when every tab would start something (then _RemoveTab shows the Agent Manager page
    //   instead of selecting it — the page took over the no-wake harbor the pinned Manager tab was).
    //   Otherwise it is the chosen replacement, logged as [close-successor].
    // Never throws: any failure is logged (Rule #18) and returns `preferred`, the pre-fix behavior. A
    //   bug here can at worst wake the neighbor again; it never leaves the strip without a selection.
    winrt::TerminalApp::Tab TerminalPage::_PickCloseSuccessorTab(const winrt::TerminalApp::Tab& preferred, const uint32_t closedSlot, const bool mruMode)
    {
        if (!preferred)
        {
            return preferred;
        }
        try
        {
            // Per-tab "would selecting it start a process" facts in strip order, plus upstream's pick as
            // an index. A strip of a few hundred tabs costs a few hundred cheap in-proc reads, once per
            // close of the focused tab, never per frame.
            const auto count = _tabs.Size();
            std::vector<bool> wouldStart(count, false);
            int preferredIndex = -1;
            for (uint32_t i = 0; i < count; ++i)
            {
                const auto candidate = _tabs.GetAt(i);
                wouldStart[i] = _TabSelectionWouldStartProcess(candidate);
                if (candidate == preferred)
                {
                    preferredIndex = static_cast<int>(i);
                }
            }
            // Fast path: upstream's successor starts nothing, so keep it (no MRU walk, no log line).
            if (preferredIndex >= 0 && !wouldStart[static_cast<size_t>(preferredIndex)])
            {
                return preferred;
            }
            // MRU order as strip indices. Only consulted in MRU mode; the list already excludes the
            // closed tab (_RemoveTab dropped it from _mruTabs before selecting).
            std::vector<int> mruOrder;
            if (mruMode)
            {
                mruOrder.reserve(_mruTabs.Size());
                for (const auto& candidate : _mruTabs)
                {
                    uint32_t idx{};
                    if (_tabs.IndexOf(candidate, idx))
                    {
                        mruOrder.push_back(static_cast<int>(idx));
                    }
                }
            }
            const int chosen = ::Agentmaster::PickCloseSuccessorIndex(static_cast<int>(closedSlot), preferredIndex, wouldStart, mruOrder, mruMode);
            if (chosen < 0 || chosen == preferredIndex)
            {
                return preferred; // every tab would start something: upstream's pick (the old behavior)
            }
            const auto replacement = _tabs.GetAt(static_cast<uint32_t>(chosen));
            // Mechanism trace (not [nav]: the user asked to close, not to go anywhere). Names both tabs so
            // "why did focus land THERE after my close" is answered straight off hooks.log.
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          L"[close-successor] left dormant " + _DescribeTabForLog(preferred) +
                                              L" asleep; focused " + _DescribeTabForLog(replacement) + L" idx=" + std::to_wstring(chosen) +
                                              (mruMode ? L" (most recently used tab that starts nothing)" : L" (nearest tab that starts nothing)") + L"\n");
            return replacement;
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PickCloseSuccessorTab");
        }
        return preferred;
    }

    // Agentmaster: re-launch (resume) a closed session from the Sessions browser. The record is
    // still in the registry (live=false); _LaunchClaudeSession resumes it (claude --resume <id>,
    // transcript-gated) with its Auto Testing + autorunner, and flips it back to live (Open). A
    // missing transcript yields a fresh id; _LaunchClaudeSession then drops the stale record so it
    // doesn't linger. (Name kept for churn; "archived" here just means the !live state.)
    // insertPosition (SESSIONS.md §9.14): the 0-based strip slot for the tab, threaded to the launch; -1 = the end
    // (Terminal's newTabPosition) — every caller before the AI search's resume tool passed nothing.
    TerminalApp::Tab TerminalPage::_RestoreArchivedSession(winrt::hstring sessionId, uint32_t insertPosition)
    {
        if (!_sessionRegistry)
        {
            return nullptr;
        }
        const auto info = _sessionRegistry->Get(std::wstring{ sessionId });
        if (!info || info->live)
        {
            return nullptr; // unknown, or already Open
        }
        // Agentmaster (FOLDER_GATE.md — THE MISSING-FOLDER GATE): the restore runs in the record's folder; one that is gone only
        // fails. The Sessions page's resume passed the same gate first (its approval, or the moved record, lets this one pass).
        if (!_FolderGatePasses(info->id, info->workingDir, L"its restore", [weak = get_weak(), sessionId, insertPosition](std::wstring) {
                if (const auto self = weak.get())
                {
                    self->_RestoreArchivedSession(sessionId, insertPosition);
                }
            }))
        {
            return nullptr;
        }
        // Kind-aware restore: a Codex record resumes via `codex resume <uuid>` (gated on its rollout),
        // a Claude record via `claude --resume <id>`. Both fall back to fresh when the transcript is gone.
        // Returns the launched tab so the caller's nav-END can name the actually-opened id (a resume that
        // degraded to fresh reports the NEW id, not the requested one).
        if (info->kind == ::Agentmaster::AgentKind::Codex)
        {
            return _LaunchCodexSession(winrt::hstring{ info->workingDir }, winrt::hstring{ info->title }, *info, {}, insertPosition);
        }
        // Native-exe-only policy gate (auto-recovering) — Claude restore only (Codex above needs no
        // claude.exe). Covers the Archive page's "Restore here" / bulk Restore / double-click and the
        // Manager's restore handler; the idempotent prompt collapses a bulk loop to one dialog.
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            _PromptClaudeMissing();
            return nullptr;
        }
        return _LaunchClaudeSession(winrt::hstring{ info->workingDir }, winrt::hstring{ info->title }, *info, {}, insertPosition);
    }

    // Agentmaster (Codex managed-session support): launch a codex.exe on a ConPTY as a MANAGED tab,
    // on the SAME path as _LaunchClaudeSession. The divergences are all Codex-inherent:
    //   * No --session-id: OUR minted `handleId` is the durable registry/persistence/tab-map key (id's
    //     role for Claude); the REAL rollout uuid (the `codex resume` target) is carried on
    //     SessionInfo.codexSessionId and FILLED by the Fleet Observer once the rollout resolves.
    //   * No hooks / no --settings: bare `codex` (config.toml governs); state comes from the C2
    //     rollout-tail (mapped onto SessionState by _ReconcileManagedCodex each probe).
    //   * Lifecycle + state only — NO stdin injector / Autorunner (driving the Codex TUI is a later
    //     phase). The user types directly into the tab's ConPTY; Autorunner is forced Off.
    // `restored` set => RESUME that conversation (reusing its handle) with its rollout uuid, gated on
    // the rollout still existing; else a fresh codex (a new rollout the observer will resolve).
    void TerminalPage::_SpawnCodexSession(winrt::hstring workingDir, winrt::hstring title, uint32_t insertPosition)
    {
        // Nav audit: the user asked for a FRESH Codex session here (the launch bar's Claude⇄Codex
        // toggle on Codex, or an External "Open New Codex Session Here"). The minted handle id lands
        // in the downstream [codex-spawn] line; the observer fills its rollout uuid on first prompt.
        ::Agentmaster::LogNav(L"open-new codex dir=" + std::wstring{ workingDir } + (_openClaudeTabInBackground ? L" [bg]" : L""));
        // Agentmaster (FOLDER_GATE.md — THE MISSING-FOLDER GATE): as a new Claude session — "Choose the folder…" opens it in the
        // folder picked.
        if (!_FolderGatePasses({}, std::wstring{ workingDir }, L"a new Codex session", [weak = get_weak(), workingDir, title, insertPosition](std::wstring newFolder) {
                if (const auto self = weak.get())
                {
                    self->_SpawnCodexSession(newFolder.empty() ? workingDir : winrt::hstring{ newFolder }, title, insertPosition);
                }
            }))
        {
            ::Agentmaster::LogNav(L"open-new codex done (held \x2014 a question decides: its folder is missing, or PowerShell 7 is)");
            return;
        }
        const auto spawnedTab = _LaunchCodexSession(workingDir, title, std::nullopt, {}, insertPosition);
        // Nav audit END (pairs with the open-new codex BEGIN above): the minted DURABLE handle id (the
        // registry/tab key). The real rollout uuid is filled later by the observer on first prompt — so
        // the [codex-spawn] mechanism line + a later _ReconcileManagedCodex carry the rollout; this END
        // names the handle the user's tab is keyed on. A begin with no done = a crash before the tab existed.
        const std::wstring spawnedId = spawnedTab ? _ClaudeSessionForTab(spawnedTab) : std::wstring{};
        ::Agentmaster::LogNav(L"open-new codex done " + (spawnedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(spawnedId))));
    }

    TerminalApp::Tab TerminalPage::_LaunchCodexSession(winrt::hstring workingDir, winrt::hstring title, std::optional<::Agentmaster::SessionInfo> restored, const std::wstring& forkFromCodexUuid, uint32_t insertPosition)
    {
        if (!_sessionRegistry)
        {
            return nullptr;
        }
        // POWERSHELL7.md: Codex is hosted in PowerShell 7 as well; the same backstop as _LaunchClaudeSession's.
        if (!_relaunchingRestoredWindowTab && !_PowerShellReady())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-blocked] no PowerShell 7; refusing to spawn codex \"" + std::wstring{ title } + L"\"\n");
            _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed, ::Agentmaster::PowerShell7MissingText());
            return nullptr;
        }

        std::wstring dir{ workingDir };
        if (dir.empty())
        {
            wchar_t up[MAX_PATH];
            const DWORD n = ::GetEnvironmentVariableW(L"USERPROFILE", up, MAX_PATH);
            dir = (n > 0 && n < MAX_PATH) ? std::wstring{ up, n } : std::wstring{ L"C:\\" };
        }
        std::wstring ttl{ title };
        if (ttl.empty())
        {
            ttl = ::Agentmaster::DeriveSessionTitle(dir);
        }

        // OUR durable handle = the registry / persistence / tab-map key. On restore REUSE the archived
        // handle (the same record flips back live); a fresh launch mints a new one.
        const std::wstring handleId = (restored && !restored->id.empty()) ? restored->id : ::Agentmaster::NewSessionId();

        // FORK (adopt a LIVE external safely) WINS over resume: `codex fork <uuid>` branches the
        // source rollout into a NEW rollout, so the source is never written to (no two-writers on one
        // rollout). Like resume, it is rollout-gated — a uuid whose rollout vanished drops to fresh.
        // The fork mints its OWN rollout; the observer resolves that NEW uuid onto codexSessionId, so a
        // forked session NEVER inherits the source's resume target.
        std::wstring forkUuid;
        if (!forkFromCodexUuid.empty() &&
            !::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), forkFromCodexUuid).empty())
        {
            forkUuid = forkFromCodexUuid;
        }
        // Resume ONLY if Codex still has a rollout for the persisted uuid (the resume target). No uuid
        // (a never-prompted archived codex) or the rollout vanished -> launch fresh in the dir (Codex
        // mints a new rollout; the observer re-resolves codexSessionId). Mirrors Claude's transcript-
        // gated resume (Rule #6). Skipped entirely when forking (fork wins).
        std::wstring resumeUuid;
        if (forkUuid.empty() && restored && !restored->codexSessionId.empty())
        {
            if (!::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), restored->codexSessionId).empty())
            {
                resumeUuid = restored->codexSessionId;
            }
        }
        // Launch codex BY FULL PATH (resolved once at engine init). ConPTY's CreateProcessW appends
        // only ".exe" and ignores PATHEXT, so a bare `codex` token would miss an npm codex.cmd and die
        // 0x80070002 (ERROR_FILE_NOT_FOUND). Empty launcher falls back to the bare token (surfaces the error).
        const std::wstring commandline = ::Agentmaster::BuildCodexCommandline(resumeUuid, forkUuid, ::Agentmaster::SharedEngine().codexExePath);

        // Child env: NO CCMGR_* (Codex has no hook bridge) — the cog's global env merged with this dir's
        // per-dir overrides (ResolveSessionEnv: dir-env.json over AppSettings.env, CCMGR_* dropped);
        // _BuildAgentConnection appends this window's AM_SESSION ownership stamp (same as a launched claude),
        // so the Fleet Observer attributes this codex to THIS window.
        const auto codexEnv = ::Agentmaster::ResolveSessionEnv(::Agentmaster::LoadAppSettings(), dir);
        // Host codex inside an interactive pwsh too (same as claude): quitting codex drops to a live
        // `PS <cwd>>` prompt instead of a dead "press Enter to restart" pane. The observer finds
        // codex.exe as a descendant of pwsh (FindDescendantByImage is descendant-OR-self), so the C1/C2
        // enrichment + state reconcile are unaffected.
        const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, commandline);
        auto connection = _BuildAgentConnection(hostedCmd, dir, ttl, codexEnv);

        Microsoft::Terminal::Settings::Model::NewTerminalArgs newTerminalArgs{};
        const auto pane = _MakePane(newTerminalArgs, winrt::TerminalApp::Tab{ nullptr }, connection);
        if (!pane)
        {
            // Silent before: a null pane (ConPTY/tab build failed) produced no tab AND no trace (see the
            // Claude launcher) — record it so a vanished Codex spawn is diagnosable.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[launch-fail] " + handleId + L" \"" + ttl + L"\" cwd=" + dir + L" (codex pane build returned null \x2014 no tab created)\n");
            return nullptr;
        }
        // Suppress closeOnExit so a finished/crashed codex leaves its tab open to read (the liveness
        // sweep archives it), exactly like a Claude pane.
        pane->WalkTree([](auto&& p) {
            if (const auto content = p->GetContent())
            {
                if (const auto term = content.try_as<winrt::TerminalApp::TerminalPaneContent>())
                {
                    if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(term))
                    {
                        impl->SuppressAutoClose();
                    }
                }
            }
        });

        // insertPosition (default -1) places the tab: -1 -> end/NewTabPosition; a tab-context-menu
        // "New Session Here" / "Fork session" passes clickedIndex+1 so the new tab lands next to it.
        const auto tab = _CreateNewTabFromPane(pane, insertPosition);
        if (tab)
        {
            _claudeTabs[handleId] = winrt::make_weak(tab); // the tab map is agent-agnostic (Activate / Archive / capture)
        }

        // Register the managed Codex record (kind=Codex) — a live card at t=0, like Claude. No injector
        // (lifecycle + state only); Autorunner forced Off (nothing to drive). codexSessionId carries the
        // resume target (kept across restore; filled later by the observer for a fresh launch).
        ::Agentmaster::SessionInfo info = restored ? *restored : ::Agentmaster::SessionInfo{};
        info.id = handleId;
        info.kind = ::Agentmaster::AgentKind::Codex;
        info.title = ttl;
        info.workingDir = dir;
        info.codexSessionId = resumeUuid.empty() ? (restored ? restored->codexSessionId : std::wstring{}) : resumeUuid;
        // Agentmaster (crash/restore state fidelity — Rule #16): mirror _LaunchClaudeSession. A reopened
        // Codex keeps its persisted WaitingForInput (Codex has no NeedsApproval/Error — the 3-state floor),
        // so a DORMANT restored Codex tab shows the triage cue before it's activated; a fresh spawn is Idle.
        // Once activated + correlated, _ReconcileManagedCodex overwrites this UNCONDITIONALLY with the
        // rollout-tail-derived state, so this seed only governs the dormant (pre-activation) window.
        info.state = restored ? ::Agentmaster::RestoredSessionState(info.state) : ::Agentmaster::SessionState::Idle;
        info.external = false; // we own this tab's ConPTY
        info.live = true;
        info.autorunner.mode = ::Agentmaster::AutorunnerMode::Off; // no driving in this phase
        if (!restored)
        {
            // Agentmaster (new-session sort placement — the _LaunchClaudeSession twin): a NEW Codex (a fresh
            // spawn or a `codex fork`) starts its activity anchor at its CREATION instant, so its card lands
            // at the top of MOST ACTIVE / MOST RECENT instead of the bottom (where the side panel's ⌖
            // scroll-to-tab then dragged the card list). For a Codex this stamp matters MORE than for
            // Claude: a managed Codex has no hooks and _ReconcileManagedCodex writes only its rollout id,
            // tab token and state, so this is the ONLY activity time it ever gets — the card holds its
            // creation-time place until other sessions' activity overtakes it. A restore keeps its
            // persisted value. Monotonic max (the field's discipline), so no existing value moves back.
            const int64_t createdNowMs = SessionCreationNowUnixMs();
            if (createdNowMs > info.lastActivityUnixMs)
            {
                info.lastActivityUnixMs = createdNowMs;
            }
            // Agentmaster (MESSAGING.md §21.25): the creation stamp, as for a Claude session (_LaunchClaudeSession) — set once.
            if (info.createdUnixMs == 0)
            {
                info.createdUnixMs = createdNowMs;
            }
        }
        _sessionRegistry->Upsert(info);

        if (tab)
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                _SetClaudeTabTextPinned(impl, winrt::hstring{ ttl }); // pinned: registry->tab, no write-back
            }
            _ApplySessionTabColor(tab, handleId, dir); // mode-aware tab color (per-dir / individual / inferred)
            _AttachClaudeOverlay(tab, handleId); // the per-tab badge (status color from the record's state)
            if (const auto s = _sessionRegistry->Get(handleId))
            {
                _SetTabAgentDot(tab, AgentStatusColorFor(s->state), /*dormant*/ false, handleId, AgentStateWord(s->state));
            }
            _RefreshTabTags(handleId); // bookmark tags: a managed Codex tab wears its badges too
            _RefreshTabNote(handleId); // SESSION_NOTES.md §4b: and its note glyph
            _NoteLaunchedSessionTab(tab, handleId); // Agentmaster (MGR-K1): the _LaunchClaudeSession twin — a page launch's id, or the lens sync
        }

        const std::wstring tag = !forkUuid.empty() ? L"[codex-fork] " : (!resumeUuid.empty() ? L"[codex-resume] " : (restored ? L"[codex-restore-fresh] " : L"[codex-spawn] "));
        const std::wstring rolloutNote = !forkUuid.empty() ? (L" (forked from " + forkUuid + L")") : (resumeUuid.empty() ? L"" : (L" (rollout " + resumeUuid + L")"));
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      tag + handleId + rolloutNote + L" \"" + ttl + L"\" cwd=" + dir + L"\n");
        return tab;
    }

    // Agentmaster (Codex): adopt an EXTERNAL (observe-only) codex from the Explorer Tree's EXTERNAL
    // scope — the Codex analog of _AdoptExternalClaude. We host no ConPTY for the foreign codex, so we
    // can't drive it (Rule #13); "adopt" brings its CONVERSATION (its rollout) under management in a
    // NEW managed tab. `fork` picks the two-writers-safe path (the user chose in the Adopt dialog):
    //   * fork == true  -> `codex fork <uuid>` branches the rollout into a NEW one; the source rollout
    //                      is untouched, so it is SAFE even though the original codex keeps running.
    //   * fork == false -> `codex resume <uuid>` continues the SAME rollout (true take-over) — the
    //                      user chose "Resume anyway" and is expected to stop the original first.
    // Resolve the rollout uuid (cwd + process-start, Rule #14). No rollout yet (never prompted) -> a
    // fresh managed codex in the same dir (both branches degrade to fresh). _LaunchCodexSession gates
    // both the resume AND the fork on the rollout still existing.
    void TerminalPage::_AdoptExternalCodex(uint32_t pid, winrt::hstring cwd, bool fork)
    {
        // POWERSHELL7.md: adopting starts a session here; the one outside goes on untouched while this waits.
        if (!_PowerShellGatePasses(L"adopting a Codex session", [weak = get_weak(), pid, cwd, fork]() {
                if (const auto self = weak.get())
                {
                    self->_AdoptExternalCodex(pid, cwd, fork);
                }
            }))
        {
            return;
        }
        const std::wstring dir{ cwd };
        const int64_t start = ::Agentmaster::ProcessStartUnixMs(pid);
        const std::wstring uuid = ::Agentmaster::ResolveCodexSession(dir, start).sessionId;
        // Nav audit: the user adopted an EXTERNAL codex (rollout resolved from cwd+start). fork =
        // branch a copy into a new rollout; resume = take it over. Downstream [adopt-codex]/[codex-*]
        // carry the managed handle.
        ::Agentmaster::LogNav(L"adopt-codex pid=" + std::to_wstring(pid) + L" " + ::Agentmaster::ShortId(uuid) + (fork ? L" (fork-a-copy)" : L" (resume/take-over)") + L" cwd=" + dir);

        if (fork && !uuid.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          std::wstring{ L"[adopt-codex] pid=" } + std::to_wstring(pid) + L" cwd=" + dir + L" -> fork " + uuid + L"\n");
            const auto adoptedTab = _LaunchCodexSession(cwd, winrt::hstring{}, std::nullopt, uuid); // fork: new rollout, source untouched
            // Nav audit END (pairs with the adopt-codex BEGIN above): the NEW managed handle id of the
            // forked-copy tab. A begin with no done = a crash before the managed tab was created.
            const std::wstring adoptedId = adoptedTab ? _ClaudeSessionForTab(adoptedTab) : std::wstring{};
            ::Agentmaster::LogNav(L"adopt-codex done " + (adoptedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(adoptedId))) + L" (fork of " + ::Agentmaster::ShortId(uuid) + L")");
            return;
        }

        std::optional<::Agentmaster::SessionInfo> restored;
        if (!uuid.empty())
        {
            ::Agentmaster::SessionInfo info{};
            info.kind = ::Agentmaster::AgentKind::Codex;
            info.workingDir = dir;
            info.codexSessionId = uuid; // _LaunchCodexSession gates the resume on this rollout existing
            restored = std::move(info);
        }
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      std::wstring{ L"[adopt-codex] pid=" } + std::to_wstring(pid) + L" cwd=" + dir +
                                          L" -> " + (uuid.empty() ? std::wstring{ L"(fresh \x2014 no rollout)" } : (L"resume " + uuid)) + L"\n");
        const auto adoptedTab = _LaunchCodexSession(cwd, winrt::hstring{}, restored);
        // Nav audit END (pairs with the adopt-codex BEGIN above): the NEW managed handle id of the
        // take-over (resume) tab — or a fresh handle when the external had no rollout yet.
        const std::wstring adoptedId = adoptedTab ? _ClaudeSessionForTab(adoptedTab) : std::wstring{};
        ::Agentmaster::LogNav(L"adopt-codex done " + (adoptedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(adoptedId))) + (uuid.empty() ? std::wstring{ L" (fresh \x2014 no rollout)" } : (L" (resume of " + ::Agentmaster::ShortId(uuid) + L")")));
    }

    // Agentmaster (Fleet Observer): adopt an EXTERNAL (observe-only) claude from the Explorer Tree's
    // EXTERNAL scope. We host no ConPTY for the foreign process, so we can NEVER inject into the live
    // external (Rule #9/#13) — "adopt" instead brings its CONVERSATION under management in a NEW
    // managed, controllable tab. `fork` picks the two-writers-safe path (the user chose in the Adopt
    // dialog):
    //   * fork == true  -> claude --resume <id> --fork-session --session-id <new> branches the
    //                      conversation into a NEW transcript; the source <id>.jsonl is untouched, so
    //                      it is SAFE even though the original external keeps running (the proven
    //                      _ForkSessionFromDisk path — safe on a LIVE parent).
    //   * fork == false -> claude --resume <id> continues the SAME conversation (true take-over) — the
    //                      user chose "Resume anyway" and is expected to stop the original first to
    //                      avoid two writers on one transcript.
    // Resolve the conversation id: the observer's External row first (the conversation the external is
    // on NOW — presence-resolved, so it follows the external's own /clear and /resume), else cwd +
    // process-start -> ResolveSessionId (Rule #14). No transcript
    // yet (never prompted -> id "") -> a fresh managed session in the same dir (both branches degrade
    // to fresh). _LaunchClaudeSession transcript-gates both --resume and the fork, so a transcript that
    // vanished between resolve and launch also degrades to fresh rather than dying on "No conversation
    // found".
    void TerminalPage::_AdoptExternalClaude(uint32_t pid, winrt::hstring cwd, bool fork)
    {
        // POWERSHELL7.md: adopting starts a session here; the one outside goes on untouched while this waits.
        if (!_PowerShellGatePasses(L"adopting a Claude session", [weak = get_weak(), pid, cwd, fork]() {
                if (const auto self = weak.get())
                {
                    self->_AdoptExternalClaude(pid, cwd, fork);
                }
            }))
        {
            return;
        }
        // Native-exe-only policy gate (auto-recovering): adopt resumes/forks the external's conversation
        // into a NEW managed claude (a launch). The Manager's external-row Adopt already gates with the
        // rich modal upstream, so when Claude is missing this is reached only via non-Manager callers —
        // prompt with the page dialog rather than no-op'ing at _LaunchClaudeSession's backstop.
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            _PromptClaudeMissing();
            return;
        }
        const std::wstring dir{ cwd };
        const int64_t start = ::Agentmaster::ProcessStartUnixMs(pid);
        // Agentmaster: adopt the conversation the external is on NOW — the Fleet Observer's published
        // External row carries it (claude's own pid-validated presence heartbeat, else its explicit
        // --session-id / --resume <guid>). The bare cwd + start heuristic below is only the fallback:
        // it names the conversation the process STARTED with, so after the external ran /clear an
        // Adopt resumed (or forked) the OLD conversation, and it resolves nothing for a
        // `claude --continue` whose resumed transcript predates the process. The row is matched by pid
        // AND start time (a recycled pid must never lend another process's id).
        std::wstring id;
        if (_observer)
        {
            for (const auto& ex : _observer->External())
            {
                if (ex.pid == pid && (start == 0 || ex.startUnixMs == 0 || ex.startUnixMs == start) && !ex.sessionId.empty() &&
                    ex.kind != ::Agentmaster::AgentKind::Codex)
                {
                    id = ex.sessionId;
                    break;
                }
            }
        }
        if (id.empty())
        {
            id = ::Agentmaster::ResolveSessionId(dir, start);
        }
        // Nav audit: the user adopted an EXTERNAL claude (its conversation resolved from cwd+start).
        // fork = branch a copy into a new transcript (safe on a live external); resume = take it over.
        // The downstream [adopt-external] + [fork]/[resume] lines carry the resulting managed id.
        ::Agentmaster::LogNav(L"adopt-external pid=" + std::to_wstring(pid) + L" " + ::Agentmaster::ShortId(id) + (fork ? L" (fork-a-copy)" : L" (resume/take-over)") + L" cwd=" + dir);

        if (fork && !id.empty())
        {
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          std::wstring{ L"[adopt-external] pid=" } + std::to_wstring(pid) + L" cwd=" + dir + L" -> fork " + id + L"\n");
            const auto adoptedTab = _LaunchClaudeSession(cwd, winrt::hstring{}, std::nullopt, id); // fork: new transcript, source untouched (safe on a live external)
            // Nav audit END (pairs with the adopt-external BEGIN above): the NEW managed id of the
            // forked-copy tab. A begin with no done = a crash before the managed tab was created.
            const std::wstring adoptedId = adoptedTab ? _ClaudeSessionForTab(adoptedTab) : std::wstring{};
            // SESSION_NOTES.md §5: a fork-a-copy adoption is a fork too - the copy starts with the conversation's note (one it had
            // while Agentmaster managed it) under "a fork of <id8>". noexcept; nothing for a conversation without a note.
            _CarryNoteIntoFork(id, adoptedId);
            ::Agentmaster::LogNav(L"adopt-external done " + (adoptedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(adoptedId))) + L" (fork of " + ::Agentmaster::ShortId(id) + L")");
            return;
        }

        std::optional<::Agentmaster::SessionInfo> restored;
        if (!id.empty())
        {
            ::Agentmaster::SessionInfo info{};
            info.id = id; // _LaunchClaudeSession transcript-gates the --resume on this id
            info.workingDir = dir;
            // Adopted sessions are new to us (no persisted plan), so seed the cog's Autorunner defaults
            // as a fresh launch would — but resume the external's existing conversation.
            info.autorunner.mode = _appSettings.defaultAutorunnerMode;
            info.autorunner.maxAutoSends = _appSettings.maxAutoSends;
            info.autorunner.stopOnError = _appSettings.stopOnError;
            info.autorunner.pauseOnHumanInput = _appSettings.pauseOnHumanInput;
            restored = std::move(info);
        }
        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      std::wstring{ L"[adopt-external] pid=" } + std::to_wstring(pid) + L" cwd=" + dir +
                                          L" -> " + (id.empty() ? std::wstring{ L"(fresh \x2014 no transcript)" } : (L"resume " + id)) + L"\n");
        const auto adoptedTab = _LaunchClaudeSession(cwd, winrt::hstring{}, restored);
        // Nav audit END (pairs with the adopt-external BEGIN above): the NEW managed id of the take-over
        // (resume) tab — or a fresh id when the external had no transcript yet.
        const std::wstring adoptedId = adoptedTab ? _ClaudeSessionForTab(adoptedTab) : std::wstring{};
        ::Agentmaster::LogNav(L"adopt-external done " + (adoptedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(adoptedId))) + (id.empty() ? std::wstring{ L" (fresh \x2014 no transcript)" } : (L" (resume of " + ::Agentmaster::ShortId(id) + L")")));
    }

    // Agentmaster: which session (if any) hosts this tab? Reverse-lookup of _claudeTabs (whose
    // forward direction is sessionId -> tab). Used by the tab-close seam to recognize a Claude
    // session tab so it archives instead of plain-closing.
    std::wstring TerminalPage::_ClaudeSessionForTab(const TerminalApp::Tab& tab)
    {
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            if (const auto t = weakTab.get(); t && t == tab)
            {
                return id;
            }
        }
        return {};
    }

    // Agentmaster: which managed Claude session (if any) is BOUND to THIS connection? Match the
    // connection's WT_SESSION (== ITerminalConnection::SessionId()) against each session's tabToken (the
    // bound connection's WT_SESSION, kept current by hooks + the observer) among the sessions THIS window
    // hosts in _claudeTabs. This pinpoints the session bound to a SPECIFIC connection — NOT "a session
    // whose tab merely contains this connection" (a split tab holds several), so closing the shell
    // sibling of a Claude pane never false-matches the Claude session. Used to archive on an explicit
    // pane-close (_HandleClosePaneRequested) and to re-point the injector across a restartConnection.
    std::wstring TerminalPage::_ClaudeSessionForConnection(const TerminalConnection::ITerminalConnection& conn)
    {
        if (!_sessionRegistry || !conn)
        {
            return {};
        }
        const auto lower = [](std::wstring s) {
            for (auto& c : s)
            {
                if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            return s;
        };
        const std::wstring wt = lower(::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId()));
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            const auto info = _sessionRegistry->Get(id);
            if (info && !info->tabToken.empty() && lower(info->tabToken) == wt)
            {
                return id;
            }
        }
        return {};
    }

    // Agentmaster: build a managed-agent ConPTY connection from a ready commandline + cwd + child env.
    // Appends THIS window's AM_SESSION = "<processGuid>:<windowId>" ownership stamp LAST (so it wins over
    // any stray user `env` entry; the Fleet Observer's ClassifyRunningApp matches on the GUID prefix). The
    // SINGLE connection builder shared by _LaunchClaudeSession (spec.env carries CCMGR_* + cog env),
    // _LaunchCodexSession (cog env only — Codex has no hook bridge), and _RestartManagedSession (in-place
    // relaunch) — so all three produce the connection identically.
    TerminalConnection::ConptyConnection TerminalPage::_BuildAgentConnection(const std::wstring& commandline, const std::wstring& dir, const std::wstring& title, const std::vector<std::pair<std::wstring, std::wstring>>& env, bool inheritCursor)
    {
        auto envMap = winrt::single_threaded_map<winrt::hstring, winrt::hstring>();
        for (const auto& [k, v] : env)
        {
            envMap.Insert(winrt::hstring{ k }, winrt::hstring{ v });
        }
        if (const auto& eng = ::Agentmaster::SharedEngine(); !eng.amSession.empty() && !_windowId.empty())
        {
            envMap.Insert(winrt::hstring{ L"AM_SESSION" }, winrt::hstring{ eng.amSession + L":" + _windowId });
        }

        auto valueSet = TerminalConnection::ConptyConnection::CreateSettings(
            winrt::hstring{ commandline },
            winrt::hstring{ dir },
            winrt::hstring{ title },
            false, // reloadEnvironmentVariables
            L"", // initialEnvironment: inherit our current block
            envMap.GetView(),
            30, // rows  (the control resizes the pty to the pane on first layout)
            120, // cols
            winrt::guid{}, // WT_SESSION (auto-generated by the connection)
            winrt::guid{}); // profileGuid

        // A RESTART reuses the existing pane buffer, so inherit the cursor (no screen-clear on the swap) —
        // matching the upstream restart path. A fresh launch opens a new pane, so it leaves this off.
        if (inheritCursor)
        {
            valueSet.Insert(L"inheritCursor", winrt::Windows::Foundation::PropertyValue::CreateBoolean(true));
        }

        TerminalConnection::ConptyConnection connection{};
        connection.Initialize(valueSet);
        return connection;
    }

    // Agentmaster: which MANAGED session (Claude OR Codex) owns `conn`? Match by connection IDENTITY across
    // _claudeTabs — agent-agnostic and robust where _ClaudeSessionForConnection (keyed on tabToken ==
    // WT_SESSION) can't help: a managed Codex tab gets its tabToken only on its FIRST prompt, so a never-
    // prompted codex is unresolvable by tabToken. Walks each hosted tab's panes (a split holds several) and
    // compares the live ITerminalConnection pointer. Used by the restart path to relaunch the right agent.
    std::wstring TerminalPage::_ManagedSessionForConnection(const TerminalConnection::ITerminalConnection& conn)
    {
        if (!conn)
        {
            return {};
        }
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            const auto tab = weakTab.get();
            if (!tab)
            {
                continue;
            }
            const auto impl = _GetTabImpl(tab);
            const auto root = impl ? impl->GetRootPane() : nullptr;
            if (!root)
            {
                continue;
            }
            bool match = false;
            root->WalkTree([&](auto&& p) {
                if (const auto ctrl = p->GetTerminalControl(); ctrl && ctrl.Connection() == conn)
                {
                    match = true;
                    return true; // found — stop walking
                }
                return false;
            });
            if (match)
            {
                return id;
            }
        }
        return {};
    }

    // Agentmaster: in-place "Restart session" (WT's restartConnection) for a MANAGED Claude/Codex pane.
    // The upstream restart replays the connection's ORIGINAL launch commandline — wrong for a managed
    // agent: a fresh Claude launch's is `--session-id <id>` (NOT --resume), which after the first turn
    // collides with the now-existing transcript (claude refuses an in-use id -> the relaunch dies); a
    // fork's is `--resume <parent> --fork-session`, which would re-fork from the parent. So REBUILD the
    // connection from the CURRENT conversation state — resume <id> (transcript/rollout-gated, Rule #6),
    // else fresh reusing <id> — exactly as the launch path does, and re-point the stdin injector (Claude).
    // Returns false for a plain shell / external tab so the caller falls through to the upstream replay
    // (correct there — a shell has no conversation to resume).
    // turnChoice (HOOKS.md "Interrupted turns"): Uninterrupt — the user answered "Restart uninterrupted" to the first restart question
    // — plans the interrupt rewind again HERE (the transcript may have moved since the question), and when it is still due
    // holds the new connection's Start until the old claude has exited, appends the rewind line (_StartAfterInterruptRewind)
    // and gives the new claude CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 so it continues by itself. KeepInterrupted restarts as
    // this seam always did. StopContinuedTurn — the user answered "Restart interrupted" to the third question (the restarted
    // claude would continue a turn by itself) — restarts as KeepInterrupted, then records the stop intent on the session
    // (SessionInfo::stopForkedTurn) and arms the fork stop watch on the new connection (the tab locked, ONE Esc when the
    // continued turn runs). LetTurnContinue — "Restart uninterrupted" — restarts as KeepInterrupted. Situation B (the turn
    // died on an API error): BOTH answers take the error back (the held-Start rewind of a resume; the source's take-back of a
    // never-messaged fork's re-fork) and give the new claude CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1, so it continues the turn;
    // "Restart interrupted" then stops that continuation with the watch's ONE Esc, which leaves Claude Code's own interrupt
    // where the error was (the user's rule of 2026-11-06: "interrupted keeps but replaces error with regular interrupt").
    // A session whose stop intent is recorded (a fork's "Fork interrupted", an earlier "Restart interrupted" whose watch did
    // not finish) is watched again on its new connection — unless the answer was Uninterrupt or LetTurnContinue, the user
    // letting it run.
    bool TerminalPage::_RestartManagedSession(const TerminalApp::TerminalPaneContent& paneContent, ::Agentmaster::RestartTurnChoice turnChoice)
    {
        if (!_sessionRegistry || !paneContent)
        {
            return false;
        }
        const auto control = paneContent.GetTermControl();
        if (!control)
        {
            return false;
        }
        const auto oldConn = control.Connection();
        std::wstring managedId = _ManagedSessionForConnection(oldConn);
        if (managedId.empty() && oldConn)
        {
            // The liveness sweep archives a session whose claude died and ERASES its _claudeTabs entry
            // while deliberately leaving the dead pane open (the exit banner is for the user to read).
            // The banner's Enter-to-restart then found no map entry, fell through to the upstream
            // PROFILE replay, and the pane came back as a plain shell — the managed session silently
            // unlinked from its own tab. Recover the identity from the registry instead: the dead
            // connection's WT_SESSION is still the record's tabToken (stamped eagerly at launch/restart
            // and by every hook). Gated on !external — an ADOPTED session's tabToken is the SHELL ConPTY
            // the user typed `claude` into, and restarting that tab must replay the shell (upstream),
            // not resurrect claude over it. Freshest-wins when one ConPTY hosted several conversations
            // over time (an in-session /resume chain leaves superseded records with the same token).
            const std::wstring wt = ::Microsoft::Console::Utils::GuidToPlainString(oldConn.SessionId());
            int64_t bestFreshness = -1;
            for (const auto& s : _sessionRegistry->Snapshot())
            {
                if (!s.external && !s.tabToken.empty() && ::Agentmaster::TabTokenEq(s.tabToken, wt))
                {
                    const int64_t freshness = std::max(s.lastActivityUnixMs, s.lastHookUnixMs);
                    if (freshness > bestFreshness)
                    {
                        bestFreshness = freshness;
                        managedId = s.id;
                    }
                }
            }
            if (!managedId.empty())
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart] " + managedId + L" resolved via tabToken " + wt + L" (tab was archived by the liveness sweep \x2014 restart revives it)\n");
                // Re-link sessionId -> tab (the sweep erased it): resolve the tab hosting this pane so
                // Activate / Close / title-sync work again right away; the observer would re-bind in ~2s
                // anyway, this just removes the gap. Overlay/status-dot re-attach ride the observer bind.
                for (const auto& t : _tabs)
                {
                    const auto impl = _GetTabImpl(t);
                    const auto root = impl ? impl->GetRootPane() : nullptr;
                    if (!root)
                    {
                        continue;
                    }
                    bool hostsPane = false;
                    root->WalkTree([&](auto&& p) {
                        if (const auto ctrl = p->GetTerminalControl(); ctrl && ctrl.Connection() == oldConn)
                        {
                            hostsPane = true;
                            return true;
                        }
                        return false;
                    });
                    if (hostsPane)
                    {
                        _claudeTabs[managedId] = winrt::make_weak(t);
                        break;
                    }
                }
            }
        }
        if (managedId.empty())
        {
            return false; // not a managed agent — let the upstream restart handle it
        }
        const auto info = _sessionRegistry->Get(managedId);
        if (!info)
        {
            // Known tab but no record (a teardown race). Don't replay the buggy launch commandline.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart] no record for " + managedId + L" \x2014 skipped\n");
            return true;
        }
        // Agentmaster (FOLDER_GATE.md — THE MISSING-FOLDER GATE): the restarted claude runs in the record's folder; one that is
        // gone only fails. A restart made by hand asks (its answer restarts this pane again, the same turn choice); the automatic
        // restart and a Telegram restart are refused with the reason (no dialog). Held = HANDLED (true): the pane keeps its
        // connection, and the caller must never fall through to the upstream shell replay.
        if (!_FolderGatePasses(managedId, info->workingDir, L"its restart", [weak = get_weak(), paneContent, turnChoice](std::wstring) {
                if (const auto self = weak.get())
                {
                    self->_RestartPaneWithTurnChoice(paneContent, turnChoice);
                }
            }))
        {
            return true;
        }

        const std::wstring dir = info->workingDir;
        const std::wstring title = info->title;
        const bool isCodex = (info->kind == ::Agentmaster::AgentKind::Codex);
        bool reforked = false;
        // Agentmaster (HOOKS.md "API-error turns"): set when the resumed conversation needs the rewind line first — the
        // new connection is then swapped in WITHOUT a Start, and _StartAfterApiErrorRewind starts it after the old claude
        // (the `rewindHolders`) has exited and the line is appended. The buried turn (HOOKS.md "Interrupted turns", situation D)
        // holds the Start the same way: its lines wait for the same exit.
        bool holdStartForRewind = false;
        // Whether the held Start may take an API error back at all (AppSettings::resumeApiErrorTurns); the buried turn does not ask.
        bool rewindApiErrors = false;
        std::shared_ptr<::Agentmaster::ProcessExitWait> rewindHolders;
        // Agentmaster (HOOKS.md "Interrupted turns"): set when the user chose to continue the turn they interrupted and the
        // interrupt rewind is still due — the new connection is then swapped in WITHOUT a Start, and _StartAfterInterruptRewind
        // starts it after the old claude (`interruptHolders`) has exited and the line is appended.
        bool holdStartForInterruptRewind = false;
        std::shared_ptr<::Agentmaster::ProcessExitWait> interruptHolders;
        // Agentmaster (HOOKS.md "Background work a restart stopped — the wake"): set when this restart RESUMES the session's own
        // conversation (not a re-fork, an attach or a fresh start) and the user did not ask it to stay stopped — the wake's watch
        // is armed once the new connection is in place (below).
        bool armBackgroundWake = false;

        TerminalConnection::ConptyConnection newConn{ nullptr };
        if (isCodex)
        {
            // Resume the rollout when it still exists, else fresh (rollout-gated, Rule #6). Never fork.
            std::wstring resumeUuid;
            if (!info->codexSessionId.empty() &&
                !::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), info->codexSessionId).empty())
            {
                resumeUuid = info->codexSessionId;
            }
            const std::wstring commandline = ::Agentmaster::BuildCodexCommandline(resumeUuid, {}, ::Agentmaster::SharedEngine().codexExePath);
            // Codex child env: global cog env merged with this dir's per-dir overrides (ResolveSessionEnv,
            // CCMGR_* dropped); _BuildAgentConnection stamps AM_SESSION.
            const auto codexEnv = ::Agentmaster::ResolveSessionEnv(::Agentmaster::LoadAppSettings(), dir);
            const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, commandline);
            newConn = _BuildAgentConnection(hostedCmd, dir, title, codexEnv, /*inheritCursor*/ true);
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart] codex " + managedId + (resumeUuid.empty() ? L" (fresh)" : (L" (resume " + resumeUuid + L")")) + L"\n");
        }
        else
        {
            // Native-exe-only policy backstop (mirrors _LaunchClaudeSession): refuse if no claude.exe.
            // Auto-recovering + silent (a restart is not a fresh user launch — log, don't prompt).
            if (!::Agentmaster::EnsureClaudeAvailable())
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart-blocked] no native claude.exe; " + managedId + L"\n");
                return true; // handled (refused) — don't fall through to the buggy replay
            }
            // Threading forkParentId lets the spec RE-FORK a never-messaged fork from its source into the
            // SAME id (the [restore->refork] recipe) instead of replacing the forked branch with an empty
            // fresh conversation — the reported "restart a fork -> loads a new claude session" loss.
            const auto appSettings = ::Agentmaster::LoadAppSettings();
            // PRESETS: a restart is the same session again, so it relaunches on the session's OWN snapshot
            // (preset or model pick). Refused — not downgraded — when it can no longer compile (the key is
            // gone): the old connection stays as it is and the user is told why.
            std::optional<::Agentmaster::LaunchArgs> launchArgs;
            std::optional<::Agentmaster::CompiledClaudeLaunch> compiledLaunch;
            std::wstring launchError;
            if (!_ResolveLaunchForSpawn({}, managedId, dir, appSettings, launchArgs, compiledLaunch, launchError))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart-blocked] " + managedId + L": " + launchError + L"\n");
                _PromptPresetLaunchError(launchError);
                return true; // handled (refused) — don't fall through to the buggy replay
            }
            // Seed workspace trust HERE, at the launch seam — the spec builders are pure and never
            // touch ~/.claude.json (ClaudeSpawn.h).
            ::Agentmaster::PrepareManagedClaudeWorkspace(dir, appSettings);
            const auto spec = ::Agentmaster::BuildClaudeRestartSpec(dir, title, _hooksBridge->PipeName(), managedId, appSettings, ::Agentmaster::SharedEngine().claudeExePath, info->forkParentId, compiledLaunch ? &*compiledLaunch : nullptr);
            // Re-host in pwsh (as the launch path does) so the relaunched session keeps the same
            // quit-to-pwsh-prompt behavior rather than dying into a dead pane.
            // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): a restart that RESUMES gets the gate too. Its own old claude is
            // usually still leaving when the new script runs: the gate's 3-second grace lets it go without a word, and a claude of
            // ANOTHER window or Agentmaster on the same conversation makes the tab wait with a notice instead of starting a second.
            const auto holdGate = ::Agentmaster::ConversationHoldGateForSpec(spec);
            const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, spec.commandline, spec.authTokenEnv, holdGate ? &*holdGate : nullptr);
            // Agentmaster (HOOKS.md "Interrupted turns" — the first restart question's "Restart uninterrupted"). Planned NOW, while the old
            // claude still runs (the user answered a moment ago, but the file may have moved since: a hook's row, the old claude's
            // last lines). Only a RESUME reads the tail — a re-fork / fresh restart has no interrupt of its own to take back. When
            // the rewind is still due, the new claude gets CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 (the switch that makes it SEND the
            // continuation; a settings file that sets it off still wins — the question said so), and its Start waits for the old
            // claude's exit (that exit re-stamps the interrupt as the leaf: the API-error rewind's TIMING rule).
            auto connectionEnv = spec.env;
            const bool specResumes = spec.commandline.find(L"--fork-session") == std::wstring::npos && spec.commandline.find(L"--resume ") != std::wstring::npos;
            if (turnChoice == ::Agentmaster::RestartTurnChoice::Uninterrupt)
            {
                const auto interruptPlan = specResumes ? ::Agentmaster::PlanInterruptRewindForSession(managedId) : ::Agentmaster::InterruptRewindPlan{};
                if (interruptPlan.verdict == ::Agentmaster::InterruptRewindVerdict::Rewind)
                {
                    interruptHolders = std::make_shared<::Agentmaster::ProcessExitWait>(::Agentmaster::ProcessExitWait::ForSession(managedId));
                    // A claude in ANOTHER tab running the same conversation (OBSERVER.md §20) is not ended by this restart (the
                    // API-error rewind's rule, below): its exit would come at no known time, so the restart goes without the line.
                    const auto pids = interruptHolders->Pids();
                    const auto foreign = std::find_if(pids.begin(), pids.end(), [&](const uint32_t p) { return info->pid != 0 && p != info->pid; });
                    if (foreign != pids.end())
                    {
                        ::Agentmaster::InterruptRewindResult skipped;
                        skipped.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                        skipped.plan = interruptPlan;
                        skipped.detail = L"claude pid " + std::to_wstring(*foreign) + L" in another tab also runs this conversation (this restart cannot end it)";
                        ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeInterruptRewind(skipped, managedId, L"restart") + L"\n");
                        interruptHolders.reset();
                    }
                    else
                    {
                        holdStartForInterruptRewind = true;
                        connectionEnv.emplace_back(std::wstring{ ::Agentmaster::kClaudeResumeInterruptedTurnEnv }, L"1");
                    }
                }
                else
                {
                    // The user said "continue", but there is nothing to take back any more (or a re-fork / fresh restart reads no
                    // tail): say so, and restart as usual.
                    ::Agentmaster::InterruptRewindResult skipped;
                    skipped.outcome = interruptPlan.verdict == ::Agentmaster::InterruptRewindVerdict::NotApplicable ? ::Agentmaster::ApiErrorRewindOutcome::NotNeeded : ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                    skipped.plan = interruptPlan;
                    skipped.detail = specResumes ? interruptPlan.reason : std::wstring{ L"this restart re-forks or starts fresh (no tail of its own to rewind)" };
                    ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeInterruptRewind(skipped, managedId, L"restart") + L"\n");
                }
            }
            // Log the mode straight off the built spec (no second transcript stat / no race).
            reforked = spec.commandline.find(L"--fork-session") != std::wstring::npos;
            const bool resumed = !reforked && spec.commandline.find(L"--resume ") != std::wstring::npos;
            // The user's pick of 2026-12-04 ("Today's question, mapped"): "Restart interrupted" (StopContinuedTurn) keeps stopped
            // background work stopped; "Restart uninterrupted" (LetTurnContinue, the automatic restart's answer too) and every
            // restart nobody asked about may wake it. A stop intent recorded on the session (a "Fork interrupted" / "Restart
            // interrupted" not yet spent) holds it too, unless this very answer lets the turn go on (it is cleared below).
            const bool letsTurnGoOn = turnChoice == ::Agentmaster::RestartTurnChoice::Uninterrupt || turnChoice == ::Agentmaster::RestartTurnChoice::LetTurnContinue;
            armBackgroundWake = resumed && spec.attachJobId.empty() && turnChoice != ::Agentmaster::RestartTurnChoice::StopContinuedTurn &&
                                (!info->stopForkedTurn || letsTurnGoOn);
            // OBSERVER.md §21: an ATTACH (a live Claude Code background job runs the conversation) is neither: it reconnects the
            // tab's viewer, and the job's turn goes on. No rewind below plans for it (neither `resumed` nor `specResumes`).
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[restart] claude " + managedId +
                                                            (!spec.attachJobId.empty() ? (L" (attach to background job " + spec.attachJobId + L")") :
                                                             reforked                  ? (L" (refork from " + info->forkParentId + L")") :
                                                             resumed                   ? std::wstring{ L" (resume)" } :
                                                                                         std::wstring{ L" (fresh)" }) +
                                                            L"\n");

            // Agentmaster (HOOKS.md "API-error turns" — the API-ERROR REWIND). A RESUMED conversation whose turn died on an
            // API error gets one rewind line before the new claude reads it, so that claude CONTINUES the turn instead of
            // sitting at the error (the 2026-10-17 report: "When I restart session the session does not try to resume").
            // Planned NOW, while the old claude still runs (a tail read; a healthy restart stops at one byte scan). The
            // line itself may only land once that claude has EXITED — at exit it re-stamps the error as the active leaf —
            // so its process handles are opened here, BEFORE the swap below tells it to close, and the new connection's
            // Start is held until _StartAfterApiErrorRewind has waited and appended. Re-fork / fresh never read a tail.
            // (HOOKS.md "Interrupted turns": a tail the interrupt rewind takes back ends in the user's interrupt, never in an API
            // error — and the two never hold one Start together.)
            // HOOKS.md "Interrupted turns", situation B (the user's request of 2026-11-06: "I want restart/fork to also be able to
            // tackle this error as part of interrupted/uninterrupted choice. removing this error on a starting tab should
            // auto-continue"; and of the same day: "interrupted keeps but replaces error with regular interrupt"): an answered
            // third question takes the error back as every restart did AND gives the new claude
            // CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1, so it continues by itself even where the user's settings do not set the
            // switch (a settings file that sets it still wins — the question said so). For "Restart uninterrupted"
            // (LetTurnContinue) that continuation is the point; for "Restart interrupted" (StopContinuedTurn) the stop watch armed
            // below presses ONE Esc the moment it runs, so the turn ends in Claude Code's own "[Request interrupted by user]"
            // instead of the error. Planned BEFORE the connection is built, so the switch can ride its environment. A
            // never-messaged fork RE-FORKS its source: an answered question takes the SOURCE's error back for it (the fork's
            // take-back, beside a live source claude) — a restart nobody asked about leaves the source alone, as it always did.
            const bool answeredTurnQuestion = turnChoice == ::Agentmaster::RestartTurnChoice::LetTurnContinue || turnChoice == ::Agentmaster::RestartTurnChoice::StopContinuedTurn;
            rewindApiErrors = appSettings.resumeApiErrorTurns;
            if (appSettings.resumeApiErrorTurns && !holdStartForInterruptRewind)
            {
                if (resumed)
                {
                    const auto plan = ::Agentmaster::PlanApiErrorRewindForSession(managedId);
                    if (plan.verdict == ::Agentmaster::ApiErrorRewindVerdict::Rewind)
                    {
                        rewindHolders = std::make_shared<::Agentmaster::ProcessExitWait>(::Agentmaster::ProcessExitWait::ForSession(managedId));
                        // A claude in ANOTHER tab running the same conversation (OBSERVER.md §20) is not ended by this restart:
                        // holding this tab for it would cost the whole timeout and append nothing. Known only when the observer
                        // has bound this tab's own claude (info->pid); unknown => wait for every holder.
                        const auto pids = rewindHolders->Pids();
                        const auto foreign = std::find_if(pids.begin(), pids.end(), [&](const uint32_t p) { return info->pid != 0 && p != info->pid; });
                        if (foreign != pids.end())
                        {
                            ::Agentmaster::ApiErrorRewindResult skipped;
                            skipped.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                            skipped.plan = plan;
                            skipped.detail = L"claude pid " + std::to_wstring(*foreign) + L" in another tab also runs this conversation (this restart cannot end it)";
                            ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeApiErrorRewind(skipped, managedId, L"restart") + L"\n");
                            rewindHolders.reset();
                        }
                        else
                        {
                            holdStartForRewind = true;
                            if (answeredTurnQuestion && ::Agentmaster::ApiErrorTakeBackContinues(plan))
                            {
                                connectionEnv.emplace_back(std::wstring{ ::Agentmaster::kClaudeResumeInterruptedTurnEnv }, L"1");
                            }
                        }
                    }
                    else if (plan.verdict != ::Agentmaster::ApiErrorRewindVerdict::NotApplicable)
                    {
                        // A refusal, a torn line, an unknown shape: say why nothing was done (a healthy session says nothing).
                        ::Agentmaster::ApiErrorRewindResult skipped;
                        skipped.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                        skipped.plan = plan;
                        skipped.detail = plan.reason;
                        ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeApiErrorRewind(skipped, managedId, L"restart") + L"\n");
                    }
                }
                else if (reforked && !info->forkParentId.empty() && answeredTurnQuestion)
                {
                    const auto sourcePlan = ::Agentmaster::PlanApiErrorRewindForSession(info->forkParentId);
                    if (sourcePlan.verdict == ::Agentmaster::ApiErrorRewindVerdict::Rewind)
                    {
                        // The re-fork starts right after this (no held Start: the old claude of THIS tab is not the source's), and
                        // its loader reads the source's file, line and all.
                        const auto taken = ::Agentmaster::RewindApiErrorTailForForkSource(info->forkParentId);
                        ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeApiErrorRewind(taken, info->forkParentId, L"restart re-fork of " + ::Agentmaster::ShortId(managedId)) + L"\n");
                        if (taken.outcome == ::Agentmaster::ApiErrorRewindOutcome::Appended && ::Agentmaster::ApiErrorTakeBackContinues(taken.plan))
                        {
                            connectionEnv.emplace_back(std::wstring{ ::Agentmaster::kClaudeResumeInterruptedTurnEnv }, L"1");
                        }
                    }
                }
            }
            // Agentmaster (HOOKS.md "Interrupted turns", situation D — THE BURIED TURN; 2026-12-24, session 6c43a7ab: "The resume here
            // via restart session did not work"). A turn cut off a second time before its continuation wrote a reply ends in Claude
            // Code's own "Continue from where you left off." row, and a resume waits there: the app's next two starts and the user's
            // Restart asked nothing and resumed nothing. Taking back what hides the turn makes this restart what a restart of any
            // cut-off turn is (Claude Code goes on with it by itself), so it is done for EVERY turn choice, "Restart interrupted"
            // included: the stop watch's Esc needs the turn to run. Only where the switch is on, since with it off nothing would go on
            // after the take-back either, and never together with one of the holds above: a conversation ends in ONE thing, and the
            // take-backs of the other two close what would hide the turn again. Planned now, appended once the old claude has exited
            // (its exit names the hidden end as the leaf again).
            if (!holdStartForInterruptRewind && !holdStartForRewind && (resumed || (reforked && answeredTurnQuestion)) && ::Agentmaster::ResolveClaudeAutoContinue(dir, connectionEnv).on)
            {
                if (resumed)
                {
                    const auto buried = ::Agentmaster::PlanBuriedTurnForSession(managedId);
                    ::Agentmaster::BuriedTurnResult skipped;
                    skipped.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                    skipped.plan = buried;
                    if (buried.verdict == ::Agentmaster::BuriedTurnVerdict::TakeBack)
                    {
                        rewindHolders = std::make_shared<::Agentmaster::ProcessExitWait>(::Agentmaster::ProcessExitWait::ForSession(managedId));
                        // A claude in ANOTHER tab running the same conversation is not ended by this restart (the API-error rewind's
                        // rule, above): the restart goes without the lines.
                        const auto pids = rewindHolders->Pids();
                        const auto foreign = std::find_if(pids.begin(), pids.end(), [&](const uint32_t p) { return info->pid != 0 && p != info->pid; });
                        if (foreign != pids.end())
                        {
                            skipped.detail = L"claude pid " + std::to_wstring(*foreign) + L" in another tab also runs this conversation (this restart cannot end it)";
                            ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeBuriedTurn(skipped, managedId, L"restart") + L"\n");
                            rewindHolders.reset();
                        }
                        else
                        {
                            holdStartForRewind = true;
                        }
                    }
                    else if (buried.verdict != ::Agentmaster::BuriedTurnVerdict::NotApplicable)
                    {
                        // A torn last line, a walk past the biggest window: say why the turn stays hidden (a healthy session says nothing).
                        skipped.detail = buried.reason;
                        ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeBuriedTurn(skipped, managedId, L"restart") + L"\n");
                    }
                }
                else if (!info->forkParentId.empty())
                {
                    // A never-messaged fork RE-FORKS its source, whose hidden turn it then continues. The lines go into the SOURCE's file,
                    // so only an answered question writes them (the API error's rule, above).
                    const auto taken = ::Agentmaster::TakeBackBuriedTurnForForkSource(info->forkParentId);
                    if (taken.outcome != ::Agentmaster::ApiErrorRewindOutcome::NotNeeded)
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeBuriedTurn(taken, info->forkParentId, L"restart re-fork of " + ::Agentmaster::ShortId(managedId)) + L"\n");
                    }
                }
            }
            newConn = _BuildAgentConnection(hostedCmd, dir, title, connectionEnv, /*inheritCursor*/ true);
        }

        if (!newConn)
        {
            return true; // managed, but the rebuild failed — still don't replay the launch commandline
        }

        // Re-stamp the session's HOST IDENTITY before the swap. The new connection has a NEW WT_SESSION;
        // without this the record keeps the DEAD ConPTY's token and the liveness sweep — which pinpoints
        // the session's pane BY tabToken — finds no such connection in the tab and ARCHIVES the freshly
        // restarted session seconds later (clearing the injector + dropping the _claudeTabs entry; the
        // observed [restart] -> [liveness] dead -> [discover]/[adopt] churn). Stamping eagerly (the launch
        // path's idiom) also arms the --fork-session source-id echo guard for a RE-FORK, whose first
        // SessionStart echoes the PARENT id on this new ConPTY. live=true revives an archived (banner-
        // dead) record; the stale pid is dropped (the observer refills it from the new process); the
        // display state is normalized exactly like a restore (Rule #16 — a relaunched claude does not
        // continue the interrupted turn, so in-flight/ended states reset to Idle while the at-rest
        // "needs you" states survive); the persistence observer rides this Update, so it also saves.
        const std::wstring newWt = ::Microsoft::Console::Utils::GuidToPlainString(newConn.SessionId());
        // Agentmaster (RETIRED HOSTS — the restart half of the deactivate/restart unbind race): retire the
        // connection being replaced as this session's host BEFORE the record names the new one. The old
        // claude lives on for a few seconds while it handles its close, and until this window republishes
        // its roster (~2.5 s) the Fleet Observer still finds it under the OLD token; its observation used
        // to put that token back on the record, so the liveness sweep — seeing the new, started connection
        // but no pane holding the record's token — ARCHIVED the session right after its restart (4 of the
        // 8 release restarts in hooks.log, 1.5–2.4 s after the [restart] line). The record's own token is
        // retired too when it differs (it was stamped off yet another connection).
        std::wstring oldWt;
        if (oldConn)
        {
            oldWt = ::Microsoft::Console::Utils::GuidToPlainString(oldConn.SessionId());
            if (!oldWt.empty() && !::Agentmaster::TabTokenEq(oldWt, newWt))
            {
                _sessionRegistry->RetireHostToken(managedId, oldWt);
            }
        }
        if (!info->tabToken.empty() && !::Agentmaster::TabTokenEq(info->tabToken, newWt) && !::Agentmaster::TabTokenEq(info->tabToken, oldWt))
        {
            _sessionRegistry->RetireHostToken(managedId, info->tabToken);
        }
        _sessionRegistry->Update(managedId, [&](::Agentmaster::SessionInfo& s) {
            s.tabToken = newWt;
            s.live = true;
            s.pid = 0;
            // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"): a restart ends the old claude. If
            // the record says a turn was in flight, that turn was just cut off — remember it before the
            // normalization (RestoredMidTurnFlag). This seam needs the flag more than the others: the
            // tab stays started, so the scanner never sees it dormant.
            s.midTurnAtRestore = ::Agentmaster::RestoredMidTurnFlag(s.state, s.midTurnAtRestore);
            s.state = ::Agentmaster::RestoredSessionState(s.state);
            s.lastMessageWasQuestion = ::Agentmaster::RestoredQuestionFlag(s.state, s.lastMessageWasQuestion);
            s.pendingInput.clear(); // the old screen (and any unsent draft on it) is gone — the user
            s.pendingInputUnixMs = 0; // watched this tab restart, so an eager clear beats a 2-tick
            s.pendingPasteRefs.clear(); // revalidation flash of dots for a box that no longer exists
            if (reforked)
            {
                s.forkEchoConsumed = false; // re-arm: the re-forked process will echo the source id once
            }
        });
        // ...and the DURABLE per-session copy with it (PENDING_INPUT.md §8c). The restart-tab swap is
        // the ONE eager clear in the whole feature (a close/archive deliberately KEEPS the draft — a
        // claude that died holding an unsent message is exactly the case worth remembering), so the
        // store must not be the place the destroyed screen's draft lives on: the registry's authority
        // is already empty, which is also what makes this write's ordering guard pass.
        _PersistSessionDraft(managedId, std::wstring{});

        // Swap the connection — upstream's restart order. Deliberately NO explicit oldConn.Close() first:
        // control.Connection() (ControlCore::_closeConnection) revokes the output/state handlers and THEN
        // closes the old connection, so its teardown banner is raised into revoked handlers. An explicit
        // pre-swap Close() runs while the control is still attached — ConptyConnection::Close() blocks on
        // its output thread, whose exit handler (_LastConPtyClientDisconnected) reads the still-dying
        // client's exit code as STILL_ACTIVE and prints "[process exited with code 259 (0x00000103)]" +
        // "press Enter to restart" INTO the restarted pane (the reported banner). Same teardown, silent.
        control.HardResetWithoutErase();
        control.Connection(newConn);
        _LaneMarkAllDirty(); // UI_THREAD.md §20e: the control's connection changed — the lanes' tab table walks it again
        if (holdStartForInterruptRewind)
        {
            // HOOKS.md "Interrupted turns": the same hold for the first question's "Restart uninterrupted" — wait for the old claude, take the
            // interrupt back, THEN start.
            _StartAfterInterruptRewind(managedId, newConn, interruptHolders);
        }
        else if (holdStartForRewind)
        {
            // The API-error rewind or the buried turn (above): the swap just told the old claude to close; wait for it, append
            // the line(s), THEN start — the pane keeps showing the old screen for that second or two.
            _StartAfterApiErrorRewind(managedId, newConn, rewindHolders, rewindApiErrors);
        }
        else
        {
            newConn.Start();
        }
        // Agentmaster (HOOKS.md "Interrupted turns"): a fork whose user chose "Fork interrupted" continues its source's turn
        // again on this new claude (a re-fork reads the source again; a resume of an unfinished own tail continues it) — the stop
        // watch follows it onto the new connection. A "Restart uninterrupted" answer (to either question) is the user letting
        // it run: the intent goes.
        // The third question (the user's request of 2026-11-06): "Restart interrupted" asks for the very same stop on THIS
        // restart — the restarted claude would continue a turn by itself (its shutdown just cut a running one, or the tail is
        // unfinished). The intent is recorded first, PERSISTED like a fork's: an app closed or crashed before the Esc leaves the
        // tab's next start (a window restore, a Deactivate's wake) watched too, and _EndForkTurnStop clears it once a start
        // would continue nothing (the Esc's own interrupt row is a finished turn to Claude Code's resume). Armed AFTER the swap
        // and the (possibly held) Start above: the watch reads the connection the tab shows now, and waits while it is held.
        // Situation B's "Restart interrupted" lands here too: the error was taken back above and the switch set, so the
        // restarted claude continues the turn — and this watch's ONE Esc turns the error into a regular interrupt. (A take-back
        // that was skipped — another tab's claude runs the conversation, the setting is off — leaves the error, nothing runs,
        // and the watch ends at its idle settle.)
        if (!isCodex)
        {
            if (turnChoice == ::Agentmaster::RestartTurnChoice::StopContinuedTurn)
            {
                _sessionRegistry->Update(managedId, [](::Agentmaster::SessionInfo& s) { s.stopForkedTurn = true; });
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[fork-stop] " + ::Agentmaster::ShortId(managedId) + L" restart: the user chose \"Restart interrupted\" \x2014 the stop intent is recorded on the session\n");
                _ArmForkTurnStop(managedId, L"restart interrupted");
            }
            else if (info->stopForkedTurn)
            {
                if (turnChoice == ::Agentmaster::RestartTurnChoice::Uninterrupt || turnChoice == ::Agentmaster::RestartTurnChoice::LetTurnContinue)
                {
                    _sessionRegistry->Update(managedId, [](::Agentmaster::SessionInfo& s) { s.stopForkedTurn = false; });
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[fork-stop] " + ::Agentmaster::ShortId(managedId) + (turnChoice == ::Agentmaster::RestartTurnChoice::Uninterrupt ? std::wstring{ L" restart: the user continued the turn" } : std::wstring{ L" restart: the user chose \"Restart uninterrupted\"" }) + L" \x2014 the stop intent is cleared\n");
                }
                else
                {
                    _ArmForkTurnStop(managedId, L"restart");
                }
            }
        }

        // Agentmaster (HOOKS.md "Background work a restart stopped — the wake"): the restarted claude's first lines are watched for
        // background work the old one's last turn waited on and this restart just stopped. Its clocks start now: the connection
        // started above (or starts once a rewind's hold ends, seconds later — still well inside the notice wait).
        if (armBackgroundWake)
        {
            _ArmBackgroundWorkWake(managedId, L"restart", true);
        }

        // Re-point this session's stdin injector at the freshly-started connection (Claude only — Codex
        // has no injector in this phase). Correctness Rule #3 binds by sessionId; without this, Autorunner
        // / Send-now would keep writing to the replaced, dead connection. The observer won't fix it on its
        // own: it sees the tab still bound to <id> (alreadyBound) and skips re-binding.
        if (!isCodex)
        {
            const auto conn = newConn;
            _sessionRegistry->SetInjector(managedId, [conn](const std::wstring& text) {
                const auto* begin = reinterpret_cast<const char16_t*>(text.data());
                conn.WriteInput(winrt::array_view<const char16_t>{ begin, begin + text.size() });
            });
        }
        return true;
    }

    // Agentmaster: take back what keeps the next claude of `sessionId` from going on with its turn, once no claude runs the
    // conversation any more — the ONE step of the restart and the deactivate halves below: the API error the turn died on
    // (HOOKS.md "API-error turns"; its lines also close a row that would hide the turn again), else the rows that hide a cut-off
    // turn (HOOKS.md "Interrupted turns", situation D). Both plan again on the file as it is now, the old claude's exit lines
    // included: it may have ended the turn another way than the caller saw (a shutdown interrupt, which Claude Code continues by
    // itself, leaves nothing to take back). The callers come here for a hidden turn only where Claude Code's switch is on; one
    // that shows up only now, behind an API error that is gone, is taken back whatever the switch says: with it off the next
    // claude waits either way.
    //   sessionId — the conversation.
    //   apiErrors — whether an API error may be taken back (AppSettings::resumeApiErrorTurns).
    //   seam      — the caller, for the log.
    // Returns the hooks.log line of what was done, or of why nothing was (no "\n"). Throws std::bad_alloc only (the take-backs
    // themselves never throw). Blocking file I/O: a pool thread's work.
    static std::wstring TakeBackBeforeNextStart(const std::wstring& sessionId, const bool apiErrors, const std::wstring_view seam)
    {
        if (apiErrors)
        {
            const auto rewound = ::Agentmaster::RewindApiErrorTailForSession(sessionId);
            if (rewound.outcome != ::Agentmaster::ApiErrorRewindOutcome::NotNeeded)
            {
                return ::Agentmaster::DescribeApiErrorRewind(rewound, sessionId, seam);
            }
        }
        return ::Agentmaster::DescribeBuriedTurn(::Agentmaster::TakeBackBuriedTurnForSession(sessionId), sessionId, seam);
    }

    // Agentmaster (HOOKS.md "API-error turns"): the RESTART half of the API-error rewind and of the buried turn — see
    // TerminalPage.h for the contract. `this` is never touched after the first suspension: the page can close while the old
    // claude exits (the fire_and_forget teardown Gotcha), so everything below works on the parameters, the engine and the
    // dispatcher.
    winrt::fire_and_forget TerminalPage::_StartAfterApiErrorRewind(std::wstring sessionId, TerminalConnection::ConptyConnection newConn, std::shared_ptr<::Agentmaster::ProcessExitWait> holders, bool apiErrors)
    {
        const auto dispatcher{ Dispatcher() };
        try
        {
            co_await winrt::resume_background();
            try
            {
                // The wait and the append run on a pool thread: an exit can take a few seconds (Windows ends a console
                // client that ignores CTRL_CLOSE after 5 s), and the UI thread must not stall for it.
                const uint64_t waitStarted = ::GetTickCount64();
                std::wstring line;
                if (!holders || holders->WaitAll(::Agentmaster::kApiErrorRewindExitWaitMs))
                {
                    // Re-plans on the file as it is NOW (the old claude's exit lines included) and re-checks that no claude
                    // runs the conversation before it appends.
                    line = TakeBackBeforeNextStart(sessionId, apiErrors, L"restart");
                }
                else
                {
                    ::Agentmaster::ApiErrorRewindResult result;
                    std::wstring pids;
                    for (const auto pid : holders->Pids())
                    {
                        pids += (pids.empty() ? L"" : L", ") + std::to_wstring(pid);
                    }
                    result.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                    result.detail = L"claude pid " + pids + L" did not exit within " + std::to_wstring(::Agentmaster::kApiErrorRewindExitWaitMs / 1000) + L" s (its exit would undo the line) \x2014 started without the rewind";
                    line = ::Agentmaster::DescribeApiErrorRewind(result, sessionId, L"restart");
                }
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              line + L" (waited " +
                                                  std::to_wstring(::GetTickCount64() - waitStarted) + L" ms for " + std::to_wstring(holders ? holders->Count() : 0) + L" claude process(es))\n");
            }
            catch (...)
            {
                // Contained on the pool thread so the start below still runs: a failed rewind must never leave the
                // restarted tab without its claude.
                ::Agentmaster::AgentLogCaughtException(L"_StartAfterApiErrorRewind: wait / append");
            }

            co_await wil::resume_foreground(dispatcher);
            // Start ONLY the connection nothing has touched since the swap: a closed tab, a closed window or a second
            // restart has CLOSED it, and a start then would spawn a claude no pane shows. A tab torn out into another
            // window keeps its control and its never-started connection, which still starts there.
            if (newConn.State() == ConnectionState::NotConnected)
            {
                newConn.Start();
            }
            else
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[api-error-rewind] " + ::Agentmaster::ShortId(sessionId) + L" restart: the held connection was closed meanwhile (the tab closed or restarted again) \x2014 not started\n");
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_StartAfterApiErrorRewind");
        }
    }

    // Agentmaster (HOOKS.md "API-error turns"): the DEACTIVATE half — see TerminalPage.h. Touches no page state at all,
    // so the page closing meanwhile is harmless.
    winrt::fire_and_forget TerminalPage::_RewindApiErrorAfterExit(std::wstring sessionId, std::shared_ptr<::Agentmaster::ProcessExitWait> holders, std::wstring seam, bool apiErrors)
    {
        try
        {
            co_await winrt::resume_background();
            const uint64_t waitStarted = ::GetTickCount64();
            std::wstring line;
            if (!holders || holders->WaitAll(::Agentmaster::kApiErrorRewindExitWaitMs))
            {
                line = TakeBackBeforeNextStart(sessionId, apiErrors, seam);
            }
            else
            {
                ::Agentmaster::ApiErrorRewindResult result;
                result.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                result.detail = L"the parked claude did not exit within " + std::to_wstring(::Agentmaster::kApiErrorRewindExitWaitMs / 1000) + L" s (its exit would undo the line)";
                line = ::Agentmaster::DescribeApiErrorRewind(result, sessionId, seam);
            }
            ::Agentmaster::AppendStateLog(L"hooks.log",
                                          line + L" (waited " +
                                              std::to_wstring(::GetTickCount64() - waitStarted) + L" ms)\n");
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RewindApiErrorAfterExit");
        }
    }

    // Agentmaster (HOOKS.md "API-error turns"): the RESTORE half — see TerminalPage.h. Synchronous on purpose: the caller
    // builds the resume connection right after, and a dormant tab can start on its first layout at any moment.
    void TerminalPage::_RewindApiErrorBeforeRestore(const ::Agentmaster::SessionInfo& restored, const ::Agentmaster::AppSettings& settings)
    {
        if (restored.id.empty() || restored.kind != ::Agentmaster::AgentKind::Claude)
        {
            return;
        }
        // The cheap pre-filter: only a record whose last known state says the turn was in flight or had failed. An
        // API error that hit while Agentmaster was not watching is not seen here (the next Restart still finds it).
        if (restored.state != ::Agentmaster::SessionState::Error && !restored.midTurnAtRestore)
        {
            return;
        }
        try
        {
            if (settings.resumeApiErrorTurns)
            {
                const auto result = ::Agentmaster::RewindApiErrorTailForSession(restored.id);
                if (result.outcome != ::Agentmaster::ApiErrorRewindOutcome::NotNeeded)
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeApiErrorRewind(result, restored.id, L"restore") + L"\n");
                    return; // an API error ends this conversation: its take-back also closes what would hide the turn again
                }
            }
            // HOOKS.md "Interrupted turns", situation D: a turn that two stops in a row cut (the PC went down, the app came back and
            // continued it, the PC went down again) is hidden under Claude Code's own continuation row, and the reopened tab would
            // wait there for good. Only where the switch is on, because only there does a restored claude go on by itself; read
            // last, so a healthy record costs no settings reads.
            if (::Agentmaster::PlanBuriedTurnForSession(restored.id).verdict == ::Agentmaster::BuriedTurnVerdict::TakeBack &&
                ::Agentmaster::ResolveClaudeAutoContinue(restored.workingDir, ::Agentmaster::ResolveSessionEnv(settings, restored.workingDir)).on)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeBuriedTurn(::Agentmaster::TakeBackBuriedTurnForSession(restored.id), restored.id, L"restore") + L"\n");
            }
        }
        catch (...)
        {
            // Only the log line can throw (allocation); the launch goes on either way.
            ::Agentmaster::AgentLogCaughtException(L"_RewindApiErrorBeforeRestore");
        }
    }

    // Agentmaster (deactivate): see TerminalPage.h. Every check a park needs before it touches anything,
    // shared by _DeactivateManagedTab (which logs `skipReason`) and _DeactivateTabsFromMenu (which only
    // needs to know whether the FOCUSED tab will really be parked before it shows the Manager page).
    bool TerminalPage::_ResolveDeactivateTarget(const winrt::TerminalApp::Tab& tab,
                                                std::wstring& sessionId,
                                                std::optional<::Agentmaster::SessionInfo>& info,
                                                std::shared_ptr<Pane>& pane,
                                                TermControl& control,
                                                std::wstring& skipReason)
    {
        sessionId.clear();
        info.reset();
        pane = nullptr;
        control = nullptr;
        skipReason.clear();
        try
        {
            if (!_sessionRegistry || !_hooksBridge || !tab)
            {
                return false;
            }
            sessionId = _ClaudeSessionForTab(tab);
            if (sessionId.empty())
            {
                return false; // not a managed session tab (a plain shell / Settings) — nothing to deactivate, nothing to say
            }
            info = _sessionRegistry->Get(sessionId);
            if (!info || !info->live)
            {
                return false;
            }
            // An ADOPTED session's ConPTY hosts the USER'S OWN SHELL (they typed `claude` into it) — replacing
            // that pane's content would kill their shell and re-key the whole tab, a mutation far beyond "park
            // this tab". Refuse: deactivate is for tabs whose connection is OURS (launched/restored). The menu
            // already hides for these (SetAgentDeactivateState); this is the belt for the batch scopes.
            if (info->external)
            {
                skipReason = L"adopted/external (its ConPTY is the user's shell, not ours to swap)";
                return false;
            }
            // Never close the input box out from under an in-flight delivery/swap — the gate owner is
            // mid-verify on the very control we would close. kDeliveryGateTimeoutMs (75 s) self-heals a
            // leaked gate; the user simply retries the menu item a moment later.
            if (_sessionRegistry->DeliveryGateHeld(sessionId) || _draftSwapsInFlight.count(sessionId) != 0)
            {
                skipReason = L"a prompt delivery is mid-flight (try again in a moment)";
                return false;
            }
            // Resolve the SESSION'S OWN pane — the leaf whose connection's WT_SESSION is the record's tabToken
            // (the _RestartTabIntoFreshSession discipline): in a user split the first/active pane could be a
            // sibling shell, and replacing THAT would park the wrong pane. A token-less/unmatched walk falls
            // back to the tab's first terminal pane (the single-pane norm).
            const auto tabImpl = _GetTabImpl(tab);
            const auto rootPane = tabImpl ? tabImpl->GetRootPane() : nullptr;
            if (!rootPane)
            {
                return false;
            }
            std::shared_ptr<Pane> firstPane;
            TermControl firstControl{ nullptr };
            const std::wstring tabToken = info->tabToken;
            rootPane->WalkTree([&](const auto& p) {
                if (const auto content = p->GetContent())
                {
                    if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                    {
                        if (const auto ctrl = term.GetTermControl())
                        {
                            if (!firstControl)
                            {
                                firstControl = ctrl;
                                firstPane = p;
                            }
                            if (!tabToken.empty())
                            {
                                if (const auto conn = ctrl.Connection(); conn && ::Agentmaster::TabTokenEq(tabToken, ::Microsoft::Console::Utils::GuidToPlainString(conn.SessionId())))
                                {
                                    control = ctrl;
                                    pane = p;
                                    return true; // found the session's own pane — stop walking
                                }
                            }
                        }
                    }
                }
                return false;
            });
            if (!control)
            {
                control = firstControl;
                pane = firstPane;
            }
            if (!control || !pane)
            {
                skipReason = L"no terminal pane resolved";
                return false;
            }
            // Already dormant — a window-restored tab nobody entered yet, or one parked before: its control
            // sits on a connection that never started, i.e. it is ALREADY the state a park produces.
            if (control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
            {
                skipReason = L"already dormant";
                return false;
            }
            return true;
        }
        catch (...)
        {
            // Rule #18: a failed resolve is a skip, never a crash — the caller leaves the tab running.
            ::Agentmaster::AgentLogCaughtException(L"_ResolveDeactivateTarget");
            skipReason = L"the target could not be resolved (exception logged)";
            pane = nullptr;
            control = nullptr;
            return false;
        }
    }

    // Agentmaster (deactivate): return ONE managed session tab to EXACTLY the state a window-restored tab is
    // in before anyone enters it. A restored tab is a pane whose terminal control was built around a resume
    // connection and has NEVER been laid out — so it has no buffer, no renderer, no GPU device, and a
    // connection that never started — and the first time it is shown its one-shot layout init starts that
    // connection. Deactivate now produces that same object instead of imitating it:
    //   1. build the resume-gated connection exactly as the restore path would (a never-messaged fork
    //      re-forks from its persisted source; a transcript-less session relaunches FRESH with the SAME id;
    //      Codex resumes its rollout) — but never Start() it;
    //   2. wrap it in a donor pane with _MakePane(NewTerminalArgs{}, nullptr, conn) — the very call
    //      _LaunchClaudeSession makes for a restored tab (default profile, page-level control events);
    //   3. swap the donor's content into the session's own pane (Tab::ReplacePaneContent). The tab, its
    //      position, title, color, tags, overlay slot, splits and active pane stay; the OLD control is closed,
    //      which closes its ConPTY and with it the old claude(/codex) — a graceful CTRL_CLOSE;
    //   4. retire the old connection as the session's host (SessionRegistry::RetireHostToken) BEFORE the
    //      record is re-stamped: until the window republishes its tab roster, the Fleet Observer still sees
    //      the dying claude under the old token, and its observation used to stamp that token, its pid and its
    //      heartbeat back onto the record — the liveness sweep then archived the session and unbound the tab
    //      (the 2026-08-26 Deactivate that turned six tabs into plain PowerShell terminals);
    //   5. normalize the record exactly like a reopen (Rule #16): tabToken = the new connection, pid 0,
    //      started=false, presence cleared, state through RestoredSessionState. started=false is the dormancy
    //      contract the scheduler, the delivery pre-flight, the Enter-retry watchdog, the pending-input scan,
    //      the half-hollow tab dot and the "Activate" surfaces already honor for restored tabs; the scanner
    //      also holds every Running promotion for it (ScanSessionIsDormant), so the closed claude's last
    //      transcript lines and subagent files cannot re-light it.
    // The session KEEPS its Tests Autorunner mode, as a window restore keeps it (the mode is per session and
    // persisted) — parking a tab must never switch on auto-sends the user had turned off.
    // The unsent-draft memory is kept and re-armed (§10), as on every resume path. Waking needs nothing new:
    // entering the tab lays the control out and its own init starts the resume; "Activate Tab" and "Activate
    // All Tabs (N)" initialize it in place (InitializeWithSize). Returns true when the tab went dormant;
    // false == skipped, each meaningful skip logged. UI thread only.
    bool TerminalPage::_DeactivateManagedTab(const winrt::TerminalApp::Tab& tab)
    {
        std::wstring sid;
        std::optional<::Agentmaster::SessionInfo> info;
        std::shared_ptr<Pane> sessionPane;
        TermControl control{ nullptr };
        std::wstring skipReason;
        if (!_ResolveDeactivateTarget(tab, sid, info, sessionPane, control, skipReason))
        {
            if (!skipReason.empty())
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + ::Agentmaster::ShortId(sid) + L" skipped - " + skipReason + L"\n");
            }
            return false;
        }
        const auto sid8 = ::Agentmaster::ShortId(sid);
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return false;
        }

        const std::wstring dir = info->workingDir;
        const std::wstring title = info->title;
        const bool isCodex = (info->kind == ::Agentmaster::AgentKind::Codex);
        bool reforked = false;
        std::wstring parkMode; // what the parked connection will do when started: "resume" / "re-fork" / "fresh (same id)" — for the log
        // Agentmaster (HOOKS.md "API-error turns"): the claude processes the API-error rewind (or the buried turn's lines) must
        // outlive, opened before the swap ends the parked claude; null when nothing is due.
        std::shared_ptr<::Agentmaster::ProcessExitWait> rewindHolders;
        // Whether that wait may take an API error back at all (AppSettings::resumeApiErrorTurns); the buried turn does not ask.
        bool rewindApiErrors = false;

        // Build the DORMANT successor connection — _RestartManagedSession's construction (resume-gated;
        // a transcript-less session relaunches fresh under the SAME id, so the tab keeps its session, where
        // a window restore would mint a new id), with inheritCursor=false like every launch/restore: the
        // control it goes into is brand new, so there is no buffer to inherit and the woken agent paints
        // from home on an empty screen, exactly like a window-restored tab's first activation.
        TerminalConnection::ConptyConnection newConn{ nullptr };
        if (isCodex)
        {
            // Resume the rollout when it still exists, else fresh (rollout-gated, Rule #6). Never fork.
            std::wstring resumeUuid;
            if (!info->codexSessionId.empty() &&
                !::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), info->codexSessionId).empty())
            {
                resumeUuid = info->codexSessionId;
            }
            parkMode = resumeUuid.empty() ? L"fresh" : L"resume";
            const std::wstring commandline = ::Agentmaster::BuildCodexCommandline(resumeUuid, {}, ::Agentmaster::SharedEngine().codexExePath);
            const auto codexEnv = ::Agentmaster::ResolveSessionEnv(::Agentmaster::LoadAppSettings(), dir);
            const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, commandline);
            newConn = _BuildAgentConnection(hostedCmd, dir, title, codexEnv, /*inheritCursor*/ false);
        }
        else
        {
            // Native-exe-only policy backstop (mirrors _RestartManagedSession): without a claude.exe
            // there is no resume connection to park — better to leave the session running than swap
            // in a doomed one. Silent (log only).
            if (!::Agentmaster::EnsureClaudeAvailable())
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" blocked - no native claude.exe to build the parked resume connection\n");
                return false;
            }
            const auto appSettings = ::Agentmaster::LoadAppSettings();
            // PRESETS: the parked resume connection carries the session's own snapshot. A snapshot that no
            // longer compiles (no key) keeps the session RUNNING rather than parking it onto a connection that
            // would start on another model — silent, like the claude-missing backstop above (log only).
            std::optional<::Agentmaster::LaunchArgs> launchArgs;
            std::optional<::Agentmaster::CompiledClaudeLaunch> compiledLaunch;
            std::wstring launchError;
            if (!_ResolveLaunchForSpawn({}, sid, dir, appSettings, launchArgs, compiledLaunch, launchError))
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" blocked - its preset can't launch: " + launchError + L"\n");
                return false;
            }
            // Seed workspace trust NOW, at this launch seam (the spec builders stay pure and never
            // touch ~/.claude.json): the wake may be hours or days away, but the trust flag is
            // durable, so the woken claude can never park on the startup trust modal.
            ::Agentmaster::PrepareManagedClaudeWorkspace(dir, appSettings);
            const auto spec = ::Agentmaster::BuildClaudeRestartSpec(dir, title, _hooksBridge->PipeName(), sid, appSettings, ::Agentmaster::SharedEngine().claudeExePath, info->forkParentId, compiledLaunch ? &*compiledLaunch : nullptr);
            // Agentmaster (the CONVERSATION HOLD, OBSERVER.md §22): the parked tab's resume carries the gate, which decides when the
            // tab is entered again — hours later, perhaps, when another window or Agentmaster may run the conversation meanwhile.
            const auto holdGate = ::Agentmaster::ConversationHoldGateForSpec(spec);
            const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, spec.commandline, spec.authTokenEnv, holdGate ? &*holdGate : nullptr);
            newConn = _BuildAgentConnection(hostedCmd, dir, title, spec.env, /*inheritCursor*/ false);
            reforked = spec.commandline.find(L"--fork-session") != std::wstring::npos;
            // The same reading _RestartManagedSession logs, straight off the built commandline. OBSERVER.md §21: a conversation a
            // live Claude Code background job runs re-ATTACHES when the parked tab is entered again (the job ran on meanwhile).
            parkMode = !spec.attachJobId.empty() ? (L"attach to background job " + spec.attachJobId) :
                       reforked                  ? std::wstring{ L"re-fork" } :
                       (spec.commandline.find(L"--resume ") != std::wstring::npos ? std::wstring{ L"resume" } : std::wstring{ L"fresh (same id)" });
            // Agentmaster (HOOKS.md "API-error turns"): a parked RESUME of a conversation whose turn died on an API error
            // gets the rewind line once the claude being parked has exited (_RewindApiErrorAfterExit), so the tab wakes
            // into the interrupted turn. Gated on the record's state (a batch park of hundreds of tabs reads no transcript
            // for the healthy ones); planned now while that claude still runs, its handles opened before the swap.
            rewindApiErrors = appSettings.resumeApiErrorTurns;
            if (parkMode == L"resume" && appSettings.resumeApiErrorTurns &&
                (info->state == ::Agentmaster::SessionState::Error || info->midTurnAtRestore))
            {
                const auto plan = ::Agentmaster::PlanApiErrorRewindForSession(sid);
                if (plan.verdict == ::Agentmaster::ApiErrorRewindVerdict::Rewind)
                {
                    rewindHolders = std::make_shared<::Agentmaster::ProcessExitWait>(::Agentmaster::ProcessExitWait::ForSession(sid));
                }
                else if (plan.verdict != ::Agentmaster::ApiErrorRewindVerdict::NotApplicable)
                {
                    ::Agentmaster::ApiErrorRewindResult skipped;
                    skipped.outcome = ::Agentmaster::ApiErrorRewindOutcome::Skipped;
                    skipped.plan = plan;
                    skipped.detail = plan.reason;
                    ::Agentmaster::AppendStateLog(L"hooks.log", ::Agentmaster::DescribeApiErrorRewind(skipped, sid, L"deactivate") + L"\n");
                }
            }
            // HOOKS.md "Interrupted turns", situation D: a parked session whose turn is hidden under Claude Code's own continuation row
            // would wait when its tab is entered again, where every other cut-off turn goes on. The states whose turn the park cuts
            // count too (Running, NeedsApproval): a continuation that has not written a reply yet (a question still open, a first
            // message still streaming) dies with the park, and its row is then the conversation's end. Two small reads for such a
            // session, none for the idle ones a batch park is mostly made of.
            const bool cutOrFailed = info->state == ::Agentmaster::SessionState::Error || info->state == ::Agentmaster::SessionState::Running ||
                                     info->state == ::Agentmaster::SessionState::NeedsApproval || info->midTurnAtRestore;
            if (parkMode == L"resume" && !rewindHolders && cutOrFailed &&
                ::Agentmaster::PlanBuriedTurnForSession(sid).verdict == ::Agentmaster::BuriedTurnVerdict::TakeBack &&
                ::Agentmaster::ResolveClaudeAutoContinue(dir, spec.env).on)
            {
                rewindHolders = std::make_shared<::Agentmaster::ProcessExitWait>(::Agentmaster::ProcessExitWait::ForSession(sid));
            }
        }
        if (!newConn)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" skipped - connection build failed\n");
            return false;
        }

        // The DONOR — the restored tab's own recipe: _LaunchClaudeSession hands its never-started resume
        // connection to _MakePane(NewTerminalArgs{}, nullptr, connection), which builds a control around it
        // (the default profile; _SetupControl's page-level control events) and a leaf pane holding it. That
        // control is never laid out here (no tab shows the donor), so it stays UNINITIALIZED: no buffer, no
        // renderer, no GPU device, the connection never started. Only its content is kept; the donor pane is
        // dropped once the swap below has taken the content out of it.
        std::shared_ptr<Pane> donor;
        TerminalApp::TerminalPaneContent donorContent{ nullptr };
        TermControl newControl{ nullptr };
        try
        {
            Microsoft::Terminal::Settings::Model::NewTerminalArgs newTerminalArgs{};
            donor = _MakePane(newTerminalArgs, winrt::TerminalApp::Tab{ nullptr }, newConn);
            if (donor)
            {
                if (const auto content = donor->GetContent())
                {
                    donorContent = content.try_as<TerminalApp::TerminalPaneContent>();
                }
            }
            if (donorContent)
            {
                newControl = donorContent.GetTermControl();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeactivateManagedTab (dormant pane build)");
        }
        if (!donor || !donorContent || !newControl)
        {
            // Nothing was swapped: the never-started connection is simply released (it never spawned a
            // process), and the session keeps running untouched.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" skipped - the dormant pane could not be built (the session keeps running)\n");
            return false;
        }
        // The pane flags the launch path sets on a managed session's content, applied to the new content:
        // never auto-close on the connection's exit (the liveness sweep leaves a dead tab open for the user
        // to read — _LaunchClaudeSession's rule), and keep the managed-pane broadcast exclusion the old
        // content carried (it is set by the overlay attach, which the cog's overlay switch can skip).
        if (const auto newImpl = winrt::get_self<implementation::TerminalPaneContent>(donorContent))
        {
            newImpl->SuppressAutoClose();
            if (const auto oldContent = sessionPane->GetContent())
            {
                if (const auto oldTerm = oldContent.try_as<TerminalApp::TerminalPaneContent>())
                {
                    if (const auto oldImpl = winrt::get_self<implementation::TerminalPaneContent>(oldTerm))
                    {
                        newImpl->SetAgentManaged(oldImpl->AgentManaged());
                    }
                }
            }
        }

        // The host being replaced, read BEFORE the swap while `control` still holds the old connection.
        // Normally it IS the record's tabToken; it can differ when the record was stamped off another
        // connection, so the record's token is retired below as well.
        std::wstring oldWt;
        if (const auto oldConn = control.Connection())
        {
            oldWt = ::Microsoft::Console::Utils::GuidToPlainString(oldConn.SessionId());
        }
        const std::wstring newWt = ::Microsoft::Console::Utils::GuidToPlainString(newConn.SessionId());

        // THE SWAP. Tab::ReplacePaneContent moves the donor's content into the session's own pane and
        // CLOSES the old content (TerminalPaneContent::Close -> TermControl::Close -> ControlCore::Close ->
        // the ConPTY close): the old claude(/codex) gets the same graceful CTRL_CLOSE a pane close sends —
        // no banner, no "press Enter to restart". The tab and the pane object stay; only the control is new.
        bool swapped = false;
        try
        {
            swapped = tabImpl->ReplacePaneContent(sessionPane, donor);
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeactivateManagedTab (content swap)");
        }
        _LaneMarkAllDirty(); // UI_THREAD.md §20e: the pane's content (and its control) changed — the lanes' tab table walks it again
        if (!swapped)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" skipped - the tab refused the content swap (the session keeps running)\n");
            return false;
        }
        if (rewindHolders)
        {
            // The swap just told the parked claude to close: append the API-error rewind, or the buried turn's lines, once it
            // has (off the UI thread).
            _RewindApiErrorAfterExit(sid, rewindHolders, L"deactivate", rewindApiErrors);
        }

        // Retire the replaced host BEFORE the record names the new one (SessionRegistry::RetireHostToken):
        // until this window's next roster publish (~2.5 s) the Fleet Observer still finds the dying claude
        // under the OLD token, and its observation — like the SessionEnd it fires while closing — would
        // otherwise stamp that token, its pid and its heartbeat back onto the parked record (then the
        // liveness sweep finds no pane holding the token and archives the session: the 2026-08-26 unbind).
        if (!oldWt.empty())
        {
            _sessionRegistry->RetireHostToken(sid, oldWt);
        }
        if (!info->tabToken.empty() && !::Agentmaster::TabTokenEq(info->tabToken, oldWt) && !::Agentmaster::TabTokenEq(info->tabToken, newWt))
        {
            _sessionRegistry->RetireHostToken(sid, info->tabToken);
        }

        // Quiesce the flash/notify edge trackers to the POST state BEFORE the registry write:
        // deactivating a Running session is a deliberate park, not a completion — without this the
        // state normalize below reads as a Running -> Idle edge and raises a FALSE "Has completed …"
        // toast plus a false red "needs you" flash ring (a batch "All Tabs" would light a whole wall
        // of them). Pre-seeding prev == new makes both evaluators read no edge at all.
        const auto normalized = ::Agentmaster::RestoredSessionState(info->state);
        _agentFlashLastState[sid] = normalized;
        _agentFlashRunSpan.erase(sid);
        _agentNotifyLastState[sid] = normalized;
        _agentNotifyRunningSinceMs.erase(sid);
        _agentToastHeld.erase(sid);

        // Re-stamp the session's HOST IDENTITY + dormant-normalize, exactly as a window restore builds a
        // reopened record: the liveness sweep pinpoints the session's pane BY tabToken, so the record must
        // name the new connection; started=false is the dormancy contract every consumer keys on (and the
        // scanner's ScanSessionIsDormant hold); the display state normalizes like a reopen (Rule #16 — the
        // at-rest "needs you" states survive, in-flight/ended reset to Idle, and the question-guard flag
        // rides only a preserved needs-you state). pid and presenceStatus described the closed process.
        // The unsent-draft memory is deliberately KEPT — deactivate is a park, the archive shape
        // (PENDING_INPUT.md §5), NOT the restart-tab's watched-it-die eager clear.
        _sessionRegistry->Update(sid, [&](::Agentmaster::SessionInfo& s) {
            s.tabToken = newWt;
            s.live = true;
            s.pid = 0;
            s.started = false;
            // MESSAGING.md §21.57.8: a Deactivate is the user's park — the phone's messages still waiting in the queue become
            // LEFT OVER (runner prompts: they go once the tab is active again and its runner is Auto), in this same mutation.
            ::Agentmaster::MarkRemotePromptsLeftOver(s.queue);
            // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"): a park ends the claude. A turn
            // that was in flight is cut off by it — remember that before the normalization
            // (RestoredMidTurnFlag), exactly as the sessions.json load does for a restored tab.
            s.midTurnAtRestore = ::Agentmaster::RestoredMidTurnFlag(s.state, s.midTurnAtRestore);
            s.state = ::Agentmaster::RestoredSessionState(s.state);
            s.lastMessageWasQuestion = ::Agentmaster::RestoredQuestionFlag(s.state, s.lastMessageWasQuestion);
            s.presenceStatus.clear();
            s.presenceWaitingFor.clear();
            if (reforked)
            {
                s.forkEchoConsumed = false; // re-arm: the woken re-fork will echo the source id once
            }
        });

        // Re-point the stdin injector at the parked connection (Claude only — Codex has no injector in
        // this phase). Rule #3 binds by sessionId; a write into the never-started connection silently
        // drops, which is exactly a window-restored dormant tab's contract — and why the scheduler's
        // started-gate defers every auto-send until the tab is entered or activated.
        if (!isCodex)
        {
            const auto conn = newConn;
            _sessionRegistry->SetInjector(sid, [conn](const std::wstring& text) {
                const auto* begin = reinterpret_cast<const char16_t*>(text.data());
                conn.WriteInput(winrt::array_view<const char16_t>{ begin, begin + text.size() });
            });
        }

        // The per-tab overlay lived in the CLOSED content's slot: build it into the new content's slot, as
        // _LaunchClaudeSession does for a restored tab (it replaces the map entry; the old overlay's
        // registry observer goes with it).
        _AttachClaudeOverlay(tab, sid);
        // Agentmaster (HOOKS.md "Background work a restart stopped — the wake"): the park ends the claude together with any
        // background work its last turn waited on; when the tab is entered again, the resumed claude's first lines are watched
        // for it. A RESUME only (a re-fork, an attach or a fresh conversation stopped nothing of its own), and not while the user
        // asked the session's turn to stay stopped. Armed before the start tracking below, which starts the watch's clocks.
        if (!isCodex && parkMode == L"resume" && !info->stopForkedTurn)
        {
            _ArmBackgroundWorkWake(sid, L"deactivate", false);
        }

        // started=true the moment THIS control initializes — entering the tab lays it out, or Activate
        // initializes it in place. Named explicitly (not the tab's first control) so a split tab whose
        // first pane is a running shell cannot mark the parked session started at once.
        _TrackSessionStartedOn(sid, newControl);

        // §10 restore RE-FILL parity (PENDING_INPUT.md): the KEPT unsent-draft memory re-arms the
        // type-back, so the draft returns to the box when the tab is woken — every resume path arms,
        // and a deactivate->wake is a resume in every way that matters (the pump waits for started).
        if (!isCodex && _appSettings.restoreDraftOnResume && !info->pendingInput.empty())
        {
            // §2c: the parked claude took its in-memory pastes with it, but OUR journal kept them — so a
            // draft holding a fresh "[Pasted text #N +M lines]" now comes back whole on wake (strict resolve).
            _ArmDraftRestore(sid, info->pendingInput, _sessionRegistry->PasteJournal(sid), DraftFillOrigin::Resume, std::wstring{});
        }

        // HOOKS.md "Interrupted turns": a fork whose user chose "Fork interrupted" continues its source's turn again when this
        // parked connection is woken (it re-forks, or resumes an unfinished tail) — the stop watch waits for that start (its
        // dormant phase costs a 1 s timer tick until the tab is entered).
        if (!isCodex && info->stopForkedTurn)
        {
            _ArmForkTurnStop(sid, L"deactivate");
        }

        ::Agentmaster::AppendStateLog(L"hooks.log",
                                      L"[deactivate] " + sid8 + (isCodex ? L" codex" : L" claude") + L" parked dormant \"" + title + L"\" cwd=" + dir +
                                          L" (a never-initialized control on a not-started " + parkMode +
                                          L" connection wt=" + newWt + L", replacing wt=" + oldWt + L" \x2014 starts when the tab is entered or activated)\n");
        return true;
    }

    // Agentmaster (AGENT_MANAGER.md "The low-RAM park", PRESSURE_POINTS.md item 2 - the owner's rule of 2026-12-04: park
    // "when RAM runs low", and only a session "idle and uninteracted for 24h"). Declared in TerminalPage.h. The order of
    // the checks keeps the common case free: the setting (off by default), then this window's 30-s throttle, then one
    // GlobalMemoryStatusEx, then the process-wide pacing clock - only under real pressure does it look at a single tab.
    // Each tab is judged from one LEAN registry copy (GetForCards: no queue, no texts); the one winner's queue is then read
    // from a full Get, because the lean copy's empty queue means "not copied", never "nothing queued". The park itself is
    // _DeactivateManagedTab, unchanged: it keeps the tab, draft, queue and runner mode, and refuses what it always refused.
    // Agentmaster (the "Always" mode, the owner's pick of 2026-12-21 "Always, after 24 quiet hours"; AppSettings::
    // idleParkAlways): with it on, the RAM line stops being a condition - the park judges this window's tabs at every check,
    // with the same judge, quiet time and pacing, and logs "[idle park]" instead of "[low-ram park]" when the RAM line was
    // not what made it act.
    void TerminalPage::_MaybeParkIdleTabForLowRam() noexcept
    {
        try
        {
            const uint32_t belowMb = ::Agentmaster::ClampLowRamParkBelowMb(_appSettings.lowRamParkBelowMb);
            const bool always = _appSettings.idleParkAlways;
            if ((belowMb == 0 && !always) || !_sessionRegistry || _claudeTabs.empty())
            {
                return;
            }
            const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            if (now - _lowRamParkCheckedUnixMs < ::Agentmaster::kLowRamParkCheckMs && now >= _lowRamParkCheckedUnixMs)
            {
                return; // checked within the last 30 s (a clock that jumped BACK re-arms the check at once)
            }
            _lowRamParkCheckedUnixMs = now;
            MEMORYSTATUSEX mem{};
            mem.dwLength = sizeof(mem);
            // A failed reading stops only the RAM-line mode: "Always" needs no reading (the log then says 0 MB free).
            const bool memRead = ::GlobalMemoryStatusEx(&mem) != FALSE;
            if (!memRead && !always)
            {
                return;
            }
            const uint64_t availMb = memRead ? mem.ullAvailPhys / (1024ull * 1024ull) : 0;
            if (!::Agentmaster::IdleParkWanted(availMb, memRead ? belowMb : 0, always))
            {
                return;
            }
            // Which mode acts, for the log: the RAM line when it is crossed (also with "Always" on), else "Always".
            const bool forLowRam = memRead && ::Agentmaster::IdleParkIsForLowRam(availMb, belowMb);
            auto& engine = ::Agentmaster::SharedEngine();
            int64_t lastPark = engine.lowRamParkLastUnixMs.load(std::memory_order_acquire);
            if (now - lastPark < ::Agentmaster::kLowRamParkGapMs && now >= lastPark)
            {
                return; // some window parked a tab within the last minute: let the RAM reading settle first
            }

            // The quietest tab of THIS window that may go. The window's own on-screen tab never does.
            const uint32_t idleHours = ::Agentmaster::ClampLowRamParkIdleHours(_appSettings.lowRamParkIdleHours);
            const auto shown = _managerPageVisible ? winrt::TerminalApp::Tab{ nullptr } : _GetFocusedTab();
            winrt::TerminalApp::Tab best{ nullptr };
            std::wstring bestId;
            int64_t bestQuiet = 0;
            size_t blockedByQueue = 0;
            for (const auto& [id, weakTab] : _claudeTabs)
            {
                const auto tab = weakTab.get();
                if (!tab)
                {
                    continue;
                }
                const auto rec = _sessionRegistry->GetForCards(id);
                if (!rec)
                {
                    continue;
                }
                auto facts = ::Agentmaster::LowRamParkFactsOf(*rec, now);
                facts.onScreen = shown && tab == shown;
                if (::Agentmaster::JudgeLowRamPark(facts, now, idleHours) != ::Agentmaster::LowRamParkVerdict::Park)
                {
                    continue;
                }
                const int64_t quiet = ::Agentmaster::LowRamParkQuietSinceUnixMs(facts);
                if (best && !::Agentmaster::LowRamParkGoesFirst(quiet, id, bestQuiet, bestId))
                {
                    continue; // a quieter tab is already the candidate: skip the full copy below
                }
                // The full record, for the queue only (a Pending prompt, or a Sent one not yet echoed, keeps the tab).
                const auto full = _sessionRegistry->Get(id);
                if (!full || ::Agentmaster::LowRamParkQueueHolds(*full))
                {
                    ++blockedByQueue;
                    continue;
                }
                best = tab;
                bestId = id;
                bestQuiet = quiet;
            }
            if (!best)
            {
                return; // nothing here may go (other windows judge their own tabs)
            }
            // Claim the process-wide slot: only the window whose compare-exchange moves the clock parks now.
            if (!engine.lowRamParkLastUnixMs.compare_exchange_strong(lastPark, now, std::memory_order_acq_rel))
            {
                return;
            }
            const int64_t quietHours = (now - bestQuiet) / 3'600'000;
            if (forLowRam)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[low-ram park] " + ::Agentmaster::ShortId(bestId) + L" free RAM " + std::to_wstring(availMb) +
                                                  L" MB < " + std::to_wstring(belowMb) + L" MB; quiet " + std::to_wstring(quietHours) +
                                                  L" h (>= " + std::to_wstring(idleHours) + L" h); " + std::to_wstring(blockedByQueue) +
                                                  L" kept for a queued prompt - deactivating\n");
            }
            else
            {
                // The "Always" mode: the RAM line (if any) is not crossed; the free RAM is logged for the record.
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[idle park] " + ::Agentmaster::ShortId(bestId) + L" quiet " + std::to_wstring(quietHours) +
                                                  L" h (>= " + std::to_wstring(idleHours) + L" h); free RAM " + std::to_wstring(availMb) +
                                                  L" MB; " + std::to_wstring(blockedByQueue) + L" kept for a queued prompt - deactivating\n");
            }
            const std::wstring navWhat = forLowRam ? std::wstring{ L"low-ram park" } : std::wstring{ L"idle park" };
            ::Agentmaster::LogNav(navWhat + L" begin id=" + ::Agentmaster::ShortId(bestId));
            const bool parked = _DeactivateManagedTab(best);
            ::Agentmaster::LogNav(navWhat + L" end id=" + ::Agentmaster::ShortId(bestId) + (parked ? L" parked" : L" skipped"));
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_MaybeParkIdleTabForLowRam");
        }
    }

    // Agentmaster (deactivate): the tab context menu's "Deactivate ▸" dispatcher. scope (Tab.h's
    // kDeactivateScope* codes): 0 == this tab
    // · 1 == every OTHER managed tab in this window · 2 == EVERY managed tab in this window — the
    // literal "as if the app had just opened" (every session parked dormant, each resuming on
    // focus/activate) · 3 == every managed tab LEFT of this one · 4 == every managed tab RIGHT of this
    // one (both: this window; this tab keeps running) · 5 == every live managed session sharing this
    // tab's session's EFFECTIVE work dir, this one included · 6 == the same folder batch minus this
    // session · 7 == every tab of this window whose session is Idle ("Deactivate All Idle Tabs",
    // 2026-10-24) · 8 == every tab of this window whose session is Waiting-for-you ("Deactivate All
    // Waiting-for-you", 2026-11-04). The two STATE scopes (7, 8) park exactly _StateTabsToDeactivate(<the
    // scope's state>) at the click, this tab included when it is in that state; they have no Close twin;
    // both menus reach them through _DeactivateStateTabsAsking, which first asks "This window / All
    // windows" when other windows hold such tabs too — this dispatcher is the This-window half, and asks
    // nothing. The scopes 0–6 mirror the "Close ▸" submenu one for one. The two FOLDER scopes use the key
    // "Close ▸ Of Same Folder" uses (NormDirKey of EffectiveWorkingDir — the inferred dir while the
    // session infers, else the launch cwd) and its reach, EVERY window: the tabs this window hosts are
    // parked here, and each session hosted elsewhere is handed to its own window
    // (DeactivateSessionInOtherWindows -> _DeactivateSessionLocal there), because a park swaps a
    // terminal control and only the hosting window's UI thread may do that.
    // Batches silently pass over non-session tabs and count/log only meaningful
    // skips (adopted / already dormant / mid-delivery — logged by _DeactivateManagedTab). NO confirm
    // dialog by design: deactivate is non-destructive — the conversation stays on disk and a single
    // click resumes it — exactly like "Restart session", which also kills the process unconfirmed.
    // ⚠ That holds for the folder scopes too, although their Close twins confirm first: a folder scope
    // also stops sessions in windows the user is not looking at, mid-turn ones included.
    // The FOCUSED tab is the one special case. A parked tab holds a never-initialized control whose first
    // layout STARTS it (that is how entering the tab wakes it), so the focused tab — the one on screen —
    // must leave the screen BEFORE its control is replaced, or the replacement would be laid out within a
    // frame and restart claude at once. The Agent Manager page takes its place first (it starts nothing;
    // it is where a window reopened on a parked workspace lands, too); clicking the parked tab later is an
    // ordinary selection that lays it out and starts it. And the strip stays where it was: the right-clicked
    // tab, if it was wholly on screen, is checked again after the work (twice, see _KeepTabHeaderInView) and
    // revealed in place if a re-layout moved it out of view. UI thread only.
    //   anchorTab — the right-clicked tab, the reference point of every scope; null is a no-op.
    //   scope     — a kDeactivateScope* code; an unknown one parks nothing and is logged.
    // Returns nothing: the outcome is the [nav] deactivate-begin / deactivate-done pair in hooks.log
    // (parked / skipped counts; for a folder scope also how many sessions were handed to other windows).
    // Throws what the tab-vector and registry calls throw (WinRT errors, std::bad_alloc), and what a
    // park's bookkeeping throws AFTER its swap (the registry update, the overlay attach): those steps are
    // not guarded, so such an exception ends the batch with the remaining tabs untouched. The strip
    // snapshot, each target resolve, each pane build and each swap are guarded inside.
    void TerminalPage::_DeactivateTabsFromMenu(const winrt::TerminalApp::Tab& anchorTab, int32_t scope)
    {
        if (!anchorTab)
        {
            return;
        }
        // The scope's name in the log. The first three keep the words they always had ("this" / "others" /
        // "all"), so an old grep over hooks.log still finds them. A code this dispatcher does not know is
        // REFUSED: guessing a scope could park tabs the user never chose, and a refusal costs one retry.
        const wchar_t* scopeLabel = nullptr;
        switch (scope)
        {
        case implementation::Tab::kDeactivateScopeThisTab:
            scopeLabel = L"this";
            break;
        case implementation::Tab::kDeactivateScopeOtherTabs:
            scopeLabel = L"others";
            break;
        case implementation::Tab::kDeactivateScopeAllTabs:
            scopeLabel = L"all";
            break;
        case implementation::Tab::kDeactivateScopeTabsBefore:
            scopeLabel = L"left";
            break;
        case implementation::Tab::kDeactivateScopeTabsAfter:
            scopeLabel = L"right";
            break;
        case implementation::Tab::kDeactivateScopeSameFolder:
            scopeLabel = L"folder";
            break;
        case implementation::Tab::kDeactivateScopeOtherSameFolder:
            scopeLabel = L"folder-others";
            break;
        case implementation::Tab::kDeactivateScopeIdleTabs:
            scopeLabel = L"idle";
            break;
        case implementation::Tab::kDeactivateScopeWaitingTabs:
            scopeLabel = L"waiting"; // "Deactivate All Waiting-for-you" (2026-11-04): its row's `word` in _DeactivateStateScopeFor's table
            break;
        default:
            break;
        }
        if (!scopeLabel)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] refused - unknown scope code " + std::to_wstring(scope) + L" (nothing parked)\n");
            return;
        }
        const std::wstring scopeName{ scopeLabel };
        ::Agentmaster::LogNav(L"deactivate-begin scope=" + scopeName + L" anchor=" + _DescribeTabForLog(anchorTab));
        // Keep the tab you right-clicked in view. Parking a tab must leave the strip where it was, but on
        // 2026-10-01 a Deactivate of the focused tab in a 416-tab window left the strip on an unrelated
        // stretch of tabs (see _KeepTabHeaderInView for why a strip that size can shift under a re-layout).
        // So snapshot BEFORE anything below re-lays it out: whether the anchor's header is wholly on
        // screen, and the strip's offset + scrollable width (for the [strip] evidence line). A snapshot
        // failure only costs the keeper — the deactivate itself goes ahead.
        bool keepAnchorInView = false;
        double stripOffsetBefore = -1.0;
        double stripScrollableBefore = -1.0;
        try
        {
            keepAnchorInView = _TabHeaderStripVisibility(anchorTab) == 2;
            if (_tabStripScrollViewer)
            {
                stripOffsetBefore = _tabStripScrollViewer.HorizontalOffset();
                stripScrollableBefore = _tabStripScrollViewer.ScrollableWidth();
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_DeactivateTabsFromMenu strip snapshot");
        }
        const auto focusedTab = _GetFocusedTab();
        uint32_t parked = 0;
        uint32_t skipped = 0;
        std::vector<winrt::TerminalApp::Tab> targets;
        // Folder scopes only: the matching sessions whose tabs are NOT in this window. They are handed to
        // their hosting windows after the local parks below (a park needs the hosting window's own UI
        // objects), and `folderForLog` names the matched folder in the done line.
        std::vector<std::wstring> remoteSessionIds;
        std::wstring folderForLog;
        const bool folderScope = (scope == implementation::Tab::kDeactivateScopeSameFolder || scope == implementation::Tab::kDeactivateScopeOtherSameFolder);
        if (scope == implementation::Tab::kDeactivateScopeThisTab)
        {
            targets.push_back(anchorTab);
        }
        else if (const auto* const stateScope = _DeactivateStateScopeFor(scope))
        {
            // "Deactivate All Idle Tabs" / "Deactivate All Waiting-for-you": the anchor only names the window. The list is
            // read NOW — the states the menu grayed its item by may have moved since it opened — and it is the very list
            // that gray-out counted (_StateTabsToDeactivate with the row's state), so a session in any OTHER state — a busy
            // one, a question, an error, and for the idle item an unread answer — is never parked by it. The loop below
            // still parks each one through _DeactivateManagedTab, which re-checks and logs a late skip.
            targets = _StateTabsToDeactivate(stateScope->state);
        }
        else if (folderScope)
        {
            // The folder is the ANCHOR session's effective work dir, compared by its canonical key — exactly
            // what "Close ▸ Of Same Folder" matches on (_CloseClaudeSessionsInFolder), so the two verbs can
            // never disagree about which sessions "the same folder" names.
            const std::wstring anchorSessionId = _ClaudeSessionForTab(anchorTab);
            // Without the prompt queue: the folder comes from the directory fields alone.
            const auto anchorInfo = (!anchorSessionId.empty() && _sessionRegistry) ? _sessionRegistry->GetWithoutQueue(anchorSessionId) : std::optional<::Agentmaster::SessionInfo>{};
            if (anchorInfo)
            {
                folderForLog = ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *anchorInfo);
            }
            const std::wstring folderKey = ::Agentmaster::NormDirKey(folderForLog);
            if (folderKey.empty())
            {
                // No session on this tab any more (it was archived between the click and this handler), or a
                // record with no directory: there is no folder to match. The menu shows these items only on
                // a session tab; this is the belt. An empty key must park NOTHING — matching it would select
                // every session that has no directory.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] folder scope skipped - the right-clicked tab has no session folder to match (nothing parked)\n");
            }
            else
            {
                const bool keepAnchorRunning = (scope == implementation::Tab::kDeactivateScopeOtherSameFolder);
                // From a SNAPSHOT of the live sessions: a park mutates the registry, so it is never walked
                // live. The whole fleet is read (not just _claudeTabs) because the scope spans every window.
                for (const auto& s : _sessionRegistry->SnapshotLive())
                {
                    if (keepAnchorRunning && s.id == anchorSessionId)
                    {
                        continue; // "Other of Same Folder": the right-clicked session keeps running
                    }
                    if (::Agentmaster::NormDirKey(::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, s)) != folderKey)
                    {
                        continue; // another folder
                    }
                    const auto hostedIt = _claudeTabs.find(s.id);
                    if (const auto hostedTab = (hostedIt != _claudeTabs.end()) ? hostedIt->second.get() : nullptr)
                    {
                        // Hosted in this window: the loop below parks it. Listed once even if two session
                        // ids ever named one tab (a second park of the same tab would only read "already dormant").
                        if (std::find(targets.begin(), targets.end(), hostedTab) == targets.end())
                        {
                            targets.push_back(hostedTab);
                        }
                    }
                    else
                    {
                        // Not hosted here: its tab is in another window, or it has no tab anywhere (a session
                        // still binding, an observe-only external). The fan-out below finds out which — the
                        // one hosting window parks it, and with no host every window's sink misses.
                        remoteSessionIds.push_back(s.id);
                    }
                }
            }
        }
        else
        {
            // The strip scopes (other / all / left / right). "Left" and "right" are positions relative to the
            // anchor, so they need its strip index. A tab that left this window between the click and this
            // handler has no index here; nothing is then to its left or right, and those two scopes park
            // nothing (the done line reads parked=0).
            uint32_t anchorIndex = 0;
            const bool anchorInStrip = _tabs.IndexOf(anchorTab, anchorIndex);
            uint32_t nextIndex = 0;
            for (const auto& t : _tabs)
            {
                const uint32_t tabIndex = nextIndex++;
                if (scope == implementation::Tab::kDeactivateScopeOtherTabs && t == anchorTab)
                {
                    continue; // "Other Tabs": this one keeps running
                }
                if (scope == implementation::Tab::kDeactivateScopeTabsBefore && !(anchorInStrip && tabIndex < anchorIndex))
                {
                    continue; // "Tabs to the Left": lower strip indices only — the anchor and everything right of it keep running
                }
                if (scope == implementation::Tab::kDeactivateScopeTabsAfter && !(anchorInStrip && tabIndex > anchorIndex))
                {
                    continue; // "Tabs to the Right": higher strip indices only — the anchor and everything left of it keep running
                }
                targets.push_back(t);
            }
        }

        // Take the FOCUSED tab off screen first when it is about to be parked (see above). Only when the
        // park will really happen (_ResolveDeactivateTarget runs the same checks _DeactivateManagedTab
        // does, without acting or logging): an adopted / mid-delivery / already-dormant focused tab stays on
        // screen. A window whose page could not be shown (no page was built) keeps its focused tab RUNNING —
        // parking it in place would start it again on the next layout.
        bool keepFocusedRunning = false;
        if (focusedTab && std::find(targets.begin(), targets.end(), focusedTab) != targets.end())
        {
            std::wstring probeSid;
            std::optional<::Agentmaster::SessionInfo> probeInfo;
            std::shared_ptr<Pane> probePane;
            TermControl probeControl{ nullptr };
            std::wstring probeWhy;
            if (_ResolveDeactivateTarget(focusedTab, probeSid, probeInfo, probePane, probeControl, probeWhy))
            {
                _ShowManagerPage(L"focused tab deactivated");
                if (!_managerPageVisible)
                {
                    keepFocusedRunning = true;
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + ::Agentmaster::ShortId(probeSid) + L" skipped - it is the focused tab and the Agent Manager page could not take its place (a dormant control on screen would start at once)\n");
                }
            }
        }

        for (const auto& t : targets)
        {
            if (_ClaudeSessionForTab(t).empty())
            {
                continue; // a plain shell tab — not part of the batch, not a "skip" worth counting
            }
            if (keepFocusedRunning && t == focusedTab)
            {
                ++skipped; // logged above
                continue;
            }
            if (_DeactivateManagedTab(t))
            {
                ++parked;
            }
            else
            {
                ++skipped;
            }
        }
        // Folder scopes: hand every matching session that this window does not host to the other windows.
        // Each window's sink queues ONE dispatcher item per session and parks it there if it hosts the
        // tab, so this loop only posts work — it waits for nothing, and `parked` / `skipped` above count
        // this window's tabs alone (the hosting windows log their own begin/done pairs).
        for (const auto& remoteSessionId : remoteSessionIds)
        {
            ::Agentmaster::DeactivateSessionInOtherWindows(remoteSessionId, _windowId);
        }
        // "elsewhere" = sessions handed to other windows, NOT sessions parked there: a session with no tab
        // anywhere is counted too, and its fan-out simply finds no host.
        const std::wstring folderSuffix = folderScope ? (L" elsewhere=" + std::to_wstring(remoteSessionIds.size()) + L" dir=" + folderForLog) : std::wstring{};
        ::Agentmaster::LogNav(L"deactivate-done scope=" + scopeName + L" parked=" + std::to_wstring(parked) + L" skipped=" + std::to_wstring(skipped) + folderSuffix);
        // Only a tab that was wholly on screen is kept there: one already half off the edge was where the
        // user had scrolled the strip, and pulling it in would move the strip for no reason.
        if (keepAnchorInView)
        {
            _KeepTabHeaderInView(winrt::make_weak(anchorTab), stripOffsetBefore, stripScrollableBefore, L"deactivate");
        }
    }

    // Agentmaster (cross-window folder-deactivate): park `sessionId`'s tab IN THIS WINDOW — the receiving
    // half of the park-session sink (Engine.h RegisterWindowDeactivateSessionHandler). Another window's
    // "Deactivate ▸ Of Same Folder" / "Other of Same Folder" matched a session whose tab lives here, and
    // only this window can park it (the park swaps this pane's terminal control). It runs the ordinary
    // single-tab path — _DeactivateTabsFromMenu with the this-tab scope — rather than calling
    // _DeactivateManagedTab directly, because that path carries the one rule a bare park would break: a
    // session that is the FOCUSED tab here must leave the screen first (this window goes to its Agent
    // Manager page), or the fresh control would be laid out and restart the agent at once. It also keeps
    // every other park rule in one place: an adopted, already-dormant or mid-delivery session is skipped
    // and logged there, and the tab's header stays in view.
    // ⚠ No confirmation here, by the same design as every other Deactivate scope; a turn in progress is
    // cut off. The log tells the two origins apart: a [nav] deactivate-remote line precedes this window's
    // own deactivate-begin / deactivate-done pair.
    //   sessionId — the session to park; an id this window does not host is a miss.
    // Returns true when this window hosts the session's tab (whether or not the park then went through —
    // the done line carries parked / skipped); false on a miss, where nothing was touched.
    // Throws what _DeactivateTabsFromMenu throws; the sink that calls this contains it. UI thread only.
    bool TerminalPage::_DeactivateSessionLocal(const std::wstring& sessionId)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false; // not hosted here (another window's tab, or no tab anywhere) — the fan-out simply misses
        }
        ::Agentmaster::LogNav(L"deactivate-remote " + ::Agentmaster::ShortId(sessionId) + L" (a folder deactivate started in another window)");
        _DeactivateTabsFromMenu(tab, implementation::Tab::kDeactivateScopeThisTab);
        return true;
    }

    // Agentmaster (deactivate — the STATE scopes): the table of rows — the contract is in TerminalPage.h. A function-local
    // static array of literals: constant-initialized (no dynamic initializer to order, nothing to destroy at exit), so a
    // lookup is safe from any thread at any moment of the process's life, and noexcept.
    const TerminalPage::DeactivateStateScope* TerminalPage::_DeactivateStateScopeFor(const int32_t scope) noexcept
    {
        static constexpr DeactivateStateScope kRows[]{
            // "Deactivate All Idle Tabs" (2026-10-24). ⚠ Every text below is the one this item showed and logged before
            // the table existed, byte for byte: test_tab_lifecycle.py and flows/07 TAB-02 phases 7–8 grep them.
            {
                implementation::Tab::kDeactivateScopeIdleTabs,
                ::Agentmaster::SessionState::Idle,
                L"idle",
                L"Deactivate All Idle Tabs",
                L"idle",
                L"an idle tab",
                L"idle tab",
                L"idle",
                L"an idle-tabs deactivate",
                kDeactivateIdleSessionAction,
                L"Deactivate idle tabs",
                L"Park the session tabs whose session is Idle (the gray dot): the agent shuts down, the tab stays where it is, and focusing or activating it resumes the conversation. Sessions that are running, waiting for you, need approval, show an error or are done keep running.",
                L"No tab of this window is idle.",
            },
            // "Deactivate All Waiting-for-you" (2026-11-04). Its lead says what the park KEEPS, because that is what a
            // user parking unread answers needs to know: the state (the goldenrod dot), the unread ring, and the queue,
            // which waits until the tab is woken (the runner never sends into a dormant tab).
            {
                implementation::Tab::kDeactivateScopeWaitingTabs,
                ::Agentmaster::SessionState::WaitingForInput,
                L"waiting",
                L"Deactivate All Waiting-for-you",
                L"waiting for you",
                L"a Waiting-for-you tab",
                L"Waiting-for-you tab",
                L"Waiting-for-you",
                L"a waiting-for-you deactivate",
                kDeactivateWaitingSessionAction,
                L"Deactivate Waiting-for-you tabs",
                L"Park the session tabs whose session is Waiting-for-you (the goldenrod dot: its turn is done and it waits for your next message): the agent shuts down, the tab stays where it is and stays Waiting-for-you (its dot and unread ring stay), a prompt queued for it waits until you wake it, and focusing or activating it resumes the conversation. Sessions that are running, need approval, show an error, are idle or are done keep running.",
                L"No tab of this window is waiting for you.",
            },
        };
        for (const auto& row : kRows)
        {
            if (row.scope == scope)
            {
                return &row;
            }
        }
        return nullptr; // not a state scope: a strip / folder scope, or a code no menu raises
    }

    // Agentmaster (deactivate — the STATE scopes): this window's tabs that a state scope parks now — the contract is in
    // TerminalPage.h. Three passes keep it linear in the window's tab count (a window can hold hundreds of tabs, and both
    // menus call this for each of their two state items each time they open): the hosted sessions from _claudeTabs once
    // (a per-tab _ClaudeSessionForTab would search that map once per tab), their states in ONE lean read, and the full
    // park resolve only for the few that are in `state`.
    std::vector<winrt::TerminalApp::Tab> TerminalPage::_StateTabsToDeactivate(const ::Agentmaster::SessionState state)
    {
        std::vector<winrt::TerminalApp::Tab> result;
        if (!_sessionRegistry)
        {
            return result; // the engine is not up yet: no session to judge
        }
        // 1. The sessions this window hosts (an expired weak tab is a tab that already closed: skipped).
        std::vector<std::pair<winrt::TerminalApp::Tab, std::wstring>> hosted;
        std::vector<std::wstring> ids;
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            if (auto tab = weakTab.get())
            {
                hosted.emplace_back(std::move(tab), id);
                ids.push_back(id);
            }
        }
        if (ids.empty())
        {
            return result;
        }
        // 2. Their states in one lean read — seven small fields per session (HeadlinesOf), never the records with their
        //    queues and transcript texts. Only a LIVE session in exactly `state` stays a candidate: for the idle item,
        //    Waiting-for-you (an answer the user may not have read), Running, Needs-approval, Error and Done all keep
        //    running; for the Waiting-for-you item, Running, Needs-approval, Error, Idle and Done do. A DORMANT one
        //    (started == false: a restored tab never opened, or one parked before — for Waiting-for-you also one this very
        //    item parked, since the park keeps that state) and an ADOPTED one are dropped here too — step 3 would refuse
        //    them anyway ("already dormant", "adopted"), but only after a whole-record Get and a pane walk each, and a
        //    reopened window can hold hundreds of restored tabs in either state.
        std::unordered_set<std::wstring> matchingIds;
        for (const auto& headline : _sessionRegistry->HeadlinesOf(ids))
        {
            if (headline.live && headline.state == state && headline.started && !headline.external)
            {
                matchingIds.insert(headline.id);
            }
        }
        if (matchingIds.empty())
        {
            return result;
        }
        std::vector<std::pair<winrt::TerminalApp::Tab, std::wstring>> candidates;
        for (auto& entry : hosted)
        {
            if (matchingIds.count(entry.second) != 0)
            {
                candidates.push_back(std::move(entry));
            }
        }
        // 3. In STRIP order (so the parks and their log lines run left to right), each through the park's own checks
        //    without acting or logging (_ResolveDeactivateTarget: ours, not adopted, running — not already dormant —,
        //    not mid-delivery). A tab it refuses is left out, so the menus never count a tab the click would skip.
        for (const auto& t : _tabs)
        {
            const auto match = std::find_if(candidates.begin(), candidates.end(), [&t](const auto& c) { return c.first == t; });
            if (match == candidates.end())
            {
                continue; // a shell tab, or a session tab that is not in the scope's state
            }
            std::wstring sessionId;
            std::optional<::Agentmaster::SessionInfo> info;
            std::shared_ptr<Pane> pane;
            TermControl control{ nullptr };
            std::wstring skipReason;
            if (_ResolveDeactivateTarget(t, sessionId, info, pane, control, skipReason))
            {
                result.push_back(t);
            }
        }
        return result;
    }

    // Agentmaster (deactivate — a STATE scope in ALL windows): the other windows' sessions in `state` — the contract is in
    // TerminalPage.h. Two lean reads: every live session's binding (three strings each), then the headlines of the ones whose
    // tab this window does not host.
    std::vector<std::wstring> TerminalPage::_StateSessionsElsewhere(const ::Agentmaster::SessionState state)
    {
        std::vector<std::wstring> result;
        if (!_sessionRegistry)
        {
            return result; // the engine is not up yet: no session to judge
        }
        std::vector<std::wstring> ids;
        for (const auto& binding : _sessionRegistry->LiveTabBindings())
        {
            if (binding.tabToken.empty())
            {
                continue; // no terminal tied to it yet (a session still binding): no window has a tab of it to park
            }
            if (_claudeTabs.find(binding.id) != _claudeTabs.end())
            {
                continue; // hosted HERE: _StateTabsToDeactivate judges it, with this window's own controls
            }
            ids.push_back(binding.id);
        }
        if (ids.empty())
        {
            return result;
        }
        // The state scope's filter, the one _StateTabsToDeactivate's step 2 applies: live, in exactly `state`, its terminal
        // started (not a dormant tab — a reopened window's restored tabs are Idle or Waiting-for-you by the hundred, and a tab
        // the Waiting-for-you item parked keeps that state), and ours (not adopted).
        for (const auto& headline : _sessionRegistry->HeadlinesOf(ids))
        {
            if (headline.live && headline.state == state && headline.started && !headline.external)
            {
                result.push_back(headline.id);
            }
        }
        return result;
    }

    // Agentmaster (deactivate — the STATE scopes): the gate both menus gray a state item by — the contract is in
    // TerminalPage.h. The local list first: when this window holds a tab the item parks, the other windows' registry read is
    // never made (the answer is already "enabled").
    bool TerminalPage::_AnyStateTabToDeactivate(const ::Agentmaster::SessionState state)
    {
        return !_StateTabsToDeactivate(state).empty() || !_StateSessionsElsewhere(state).empty();
    }

    // Agentmaster (deactivate — the STATE scopes): park this window's tabs in the scope's state now — the contract is in
    // TerminalPage.h. The anchor only names the window and is the one header kept in view; the state scope reads its own list.
    void TerminalPage::_DeactivateStateTabsHere(const winrt::TerminalApp::Tab& anchorTab, const int32_t scope)
    {
        const auto* const stateScope = _DeactivateStateScopeFor(scope);
        if (!stateScope)
        {
            // Refused, never handed on: _DeactivateTabsFromMenu would read a strip or folder code as that scope and park the
            // anchor's neighbors or folder — tabs no state item ever named. Only a caller bug can get here.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] refused - scope code " + std::to_wstring(scope) + L" is not a state scope (nothing parked)\n");
            return;
        }
        winrt::TerminalApp::Tab anchor{ nullptr };
        uint32_t anchorIndex = 0;
        if (anchorTab && _tabs.IndexOf(anchorTab, anchorIndex))
        {
            anchor = anchorTab; // the right-clicked tab (or the card's session's tab) — in this strip
        }
        if (!anchor)
        {
            anchor = _GetFocusedTab(); // a card's session hosted elsewhere, or a tab that just left: the tab on screen
        }
        if (!anchor && _tabs.Size() > 0)
        {
            anchor = _tabs.GetAt(0); // the window shows its Agent Manager page: any tab names the window
        }
        if (!anchor)
        {
            ::Agentmaster::LogNav(std::wstring{ L"deactivate-" } + stateScope->word + L": this window holds no tab (nothing parked here)");
            return;
        }
        _DeactivateTabsFromMenu(anchor, stateScope->scope);
    }

    // Agentmaster (deactivate — a STATE scope in ALL windows): the hosting window's half — the contract is in TerminalPage.h.
    bool TerminalPage::_DeactivateStateSessionLocal(const std::wstring& sessionId, const int32_t scope)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false; // not hosted here (another window's tab, or no tab anywhere) — the fan-out simply misses
        }
        const std::wstring sid8 = ::Agentmaster::ShortId(sessionId);
        const auto* const stateScope = _DeactivateStateScopeFor(scope);
        if (!stateScope)
        {
            // The receiver maps each action word to its scope, so this is a caller bug, never a request to obey: a park
            // without the state check below could cut off a turn. True: the tab is here, so no other window is asked.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" left running - an all-windows state deactivate arrived with scope code " + std::to_wstring(scope) + L", which is not a state scope\n");
            return true;
        }
        // Judged again NOW, with one lean read: the answer was given a moment ago in another window, and this item may have
        // waited behind that window's own batch (every window runs on the one UI thread). A session that left the scope's
        // state since then keeps running — one that started a turn (a Waiting-for-you one: its next message arrived), or got
        // an answer, or was closed — so a state scope never cuts a turn off. The park's own checks (adopted, already
        // dormant, mid-delivery) follow in _DeactivateManagedTab and log their own skip.
        const std::vector<std::wstring> asked{ sessionId };
        const auto headlines = _sessionRegistry ? _sessionRegistry->HeadlinesOf(asked) : std::vector<::Agentmaster::SessionHeadline>{};
        if (headlines.empty() || !headlines.front().live || headlines.front().state != stateScope->state)
        {
            const std::wstring now = headlines.empty() ? std::wstring{ L"no record" } : (headlines.front().live ? ::Agentmaster::ToString(headlines.front().state) : std::wstring{ L"closed" });
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] " + sid8 + L" left running - another window's \"" + stateScope->itemText + L"\" (all windows) named it, but it is no longer " + stateScope->stateText + L" (" + now + L")\n");
            return true;
        }
        ::Agentmaster::LogNav(L"deactivate-remote " + sid8 + L" (" + stateScope->remoteNote + L" started in another window)");
        _DeactivateTabsFromMenu(tab, implementation::Tab::kDeactivateScopeThisTab);
        return true;
    }

    // Agentmaster (deactivate — the STATE scopes; the user's "Add prompt asking if to deactivate This window or All
    // windows", 2026-10-24, run by the Waiting-for-you item too since 2026-11-04): what both menus' state items run — the
    // contract is in TerminalPage.h. Every text comes from the scope's row, so the two items ask and log alike.
    safe_void_coroutine TerminalPage::_DeactivateStateTabsAsking(winrt::TerminalApp::Tab anchorTab, int32_t scope, std::wstring origin)
    {
        // The row lives in a static table (_DeactivateStateScopeFor), so this pointer stays valid across the co_await below,
        // even when the window closes while the question is up.
        const auto* const stateScope = _DeactivateStateScopeFor(scope);
        if (!stateScope)
        {
            // Refused, never guessed: a router let a strip or folder code through. Asking about it, or parking by it, could
            // reach tabs no item named.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[deactivate] refused - scope code " + std::to_wstring(scope) + L" from the " + origin + L" is not a state scope (nothing asked, nothing parked)\n");
            co_return;
        }
        const std::wstring word{ stateScope->word };
        // Both counts at the click: the menu grayed its item by them a moment ago, but a state can have moved since.
        const size_t here = _StateTabsToDeactivate(stateScope->state).size();
        const size_t elsewhere = _StateSessionsElsewhere(stateScope->state).size();
        ::Agentmaster::LogNav(L"deactivate-" + word + L"-ask from=" + origin + L" here=" + std::to_wstring(here) + L" elsewhere=" + std::to_wstring(elsewhere));
        if (here == 0 && elsewhere == 0)
        {
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer none (no " + stateScope->tabNounText + L" to park in any window; nothing asked)");
            co_return;
        }
        if (elsewhere == 0)
        {
            // No other window holds such a tab: "All windows" would do exactly what "This window" does, so nothing is asked
            // — the "Activate All Tabs" rule (a question only when its answer can differ).
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer this-window (no other window holds " + stateScope->oneTabText + L"; nothing asked)");
            _DeactivateStateTabsHere(anchorTab, scope);
            co_return;
        }
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            // No presenter (a window mid-teardown): nothing can be asked. Park this window's tabs — what the item did
            // before the question existed — and leave the other windows alone: an unasked question is never a yes.
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer this-window (no dialog presenter; nothing could be asked)");
            _DeactivateStateTabsHere(anchorTab, scope);
            co_return;
        }

        const size_t all = here + elsewhere;
        // The question. Buttons-only (a text box inside a ContentDialog gets no keypresses under XAML Islands — this one
        // needs none), agentmaster-dark like every Agentmaster dialog, worded and counted like "Activate dormant tabs".
        std::wstring body{ stateScope->questionLead };
        body += L"\n\n";
        if (here == 0)
        {
            body += std::wstring{ stateScope->noneHereText } + L"   \x2022   All windows: " + std::to_wstring(all) + L".";
        }
        else
        {
            body += L"This window: " + std::to_wstring(here) + L"   \x2022   All windows: " + std::to_wstring(all) + L".";
        }
        ContentDialog dialog;
        dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
        dialog.Title(winrt::box_value(winrt::hstring{ stateScope->questionTitle }));
        dialog.Content(winrt::box_value(winrt::hstring{ body }));
        dialog.PrimaryButtonText(winrt::hstring{ L"This window (" + std::to_wstring(here) + L")" });
        dialog.IsPrimaryButtonEnabled(here > 0); // nothing of this window to park: shown, so the choice reads, but grayed
        dialog.SecondaryButtonText(winrt::hstring{ L"All windows (" + std::to_wstring(all) + L")" });
        dialog.CloseButtonText(L"Cancel");
        // The narrower answer is the default (Enter), as in "Activate dormant tabs"; with nothing here it is Cancel, so
        // the windows the user is not looking at are reached only by a deliberate click.
        dialog.DefaultButton(here > 0 ? ContentDialogButton::Primary : ContentDialogButton::Close);

        const auto weak = get_weak();
        const auto result = co_await presenter.ShowDialog(dialog);
        // A member coroutine holds no reference to `this`: the window can have closed while the question was up. Act only
        // THROUGH `strong`, which keeps the page alive until the batch below has run (the fire_and_forget teardown class).
        const auto strong = weak.get();
        if (!strong)
        {
            co_return;
        }
        if (result == ContentDialogResult::Primary)
        {
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer this-window");
            strong->_DeactivateStateTabsHere(anchorTab, scope);
        }
        else if (result == ContentDialogResult::Secondary)
        {
            // The other windows' list read again at the answer (the question may have been up for minutes). Each session goes
            // to the one window that hosts its tab — every window's sink hops to its own dispatcher, and only the host acts,
            // judging the session again (_DeactivateStateSessionLocal, reached through the row's own action word, so the host
            // checks the same state). Handed out BEFORE this window's batch, so an exception in that batch cannot cost the
            // other windows their parks; they run after this item either way (one UI thread).
            const auto remote = strong->_StateSessionsElsewhere(stateScope->state);
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer all-windows (" + std::to_wstring(remote.size()) + L" " + stateScope->sessionAdjective + L" session(s) handed to the windows that host them)");
            for (const auto& sessionId : remote)
            {
                ::Agentmaster::RequestSessionActionInWindows(sessionId, stateScope->remoteAction, L"", {});
            }
            strong->_DeactivateStateTabsHere(anchorTab, scope);
        }
        else
        {
            // Cancel, Esc, or a dialog that was put away: the window's presenter shows one dialog at a time, and a newer
            // ShowDialog hides the one that is up (it then answers None) — never read as a choice.
            ::Agentmaster::LogNav(L"deactivate-" + word + L"-answer cancelled (Cancel, Esc, or another dialog took its place; nothing parked)");
        }
    }

    // Agentmaster (session menu "Deactivate ▸" / "Close ▸"): the hooks.log word of a scope code — see TerminalPage.h. The
    // switch over every code is also the proof that kSessionMenuScopeFavoriteAllTabs collides with none of Tab's codes: a
    // duplicate case value would not compile (C2196).
    const wchar_t* TerminalPage::_SessionMenuScopeWord(const int32_t scope, const bool close) noexcept
    {
        switch (scope)
        {
        case implementation::Tab::kDeactivateScopeThisTab:
            return L"this";
        case implementation::Tab::kDeactivateScopeOtherTabs:
            return L"others";
        case implementation::Tab::kDeactivateScopeAllTabs:
            return L"all";
        case implementation::Tab::kDeactivateScopeTabsBefore:
            return L"left";
        case implementation::Tab::kDeactivateScopeTabsAfter:
            return L"right";
        case implementation::Tab::kDeactivateScopeSameFolder:
            return L"folder";
        case implementation::Tab::kDeactivateScopeOtherSameFolder:
            return L"folder-others";
        case implementation::Tab::kDeactivateScopeIdleTabs:
            return close ? nullptr : L"idle"; // Deactivate only: no item closes the idle tabs
        case implementation::Tab::kDeactivateScopeWaitingTabs:
            return close ? nullptr : L"waiting"; // Deactivate only (2026-11-04): no item closes the Waiting-for-you tabs
        case kSessionMenuScopeFavoriteAllTabs:
            return close ? L"favorite-all" : nullptr; // Close only: no item parks and stars
        default:
            return nullptr;
        }
    }

    // Agentmaster (session menu "Deactivate ▸" / "Close ▸" — AgentManagerContent::_MakeSessionScopeSubmenu): the router —
    // see TerminalPage.h for the contract. The card / row menu was opened in THIS window, but the session's tab may live in
    // another one, and every scope is counted from that tab, in its window: the work runs where the tab is.
    void TerminalPage::_RunSessionMenuScope(const std::wstring& sessionId, const bool close, const int32_t scope)
    {
        if (sessionId.empty())
        {
            return;
        }
        const std::wstring verbWord = close ? L"close" : L"deactivate";
        const wchar_t* const scopeWord = _SessionMenuScopeWord(scope, close);
        if (!scopeWord)
        {
            // A code no item of this verb raises: refused, never guessed — a guess could park or close tabs the user never
            // chose, and a refusal costs one retry.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[session-menu] " + ::Agentmaster::ShortId(sessionId) + L" " + verbWord + L" refused - unknown scope code " + std::to_wstring(scope) + L" (nothing done)\n");
            return;
        }
        // Nav audit BEGIN: which item of which session's card / row menu. The tab menu's own lines follow (deactivate-begin /
        // -done, close-begin / -done, close-all …) — here, or in the hosting window after the hand-off line below.
        const std::wstring what = verbWord + L" " + scopeWord + L" " + ::Agentmaster::ShortId(sessionId);
        ::Agentmaster::LogNav(L"session-menu " + what);
        if (!close && _DeactivateStateScopeFor(scope))
        {
            // "Deactivate All Idle Tabs" / "Deactivate All Waiting-for-you" reach every tab in one state, not this session's
            // neighbors, so they are never handed to the session's own window: they run HERE, in the window the user clicked
            // in, and ask "This window / All windows" here when other windows hold such tabs too — "This window" is the one
            // the question shows in. The session's tab anchors the batch when this window hosts it (null otherwise:
            // _DeactivateStateTabsHere picks a tab).
            const auto hostedIt = _claudeTabs.find(sessionId);
            const auto hostedTab = (hostedIt != _claudeTabs.end()) ? hostedIt->second.get() : nullptr;
            _DeactivateStateTabsAsking(hostedTab, scope, L"session menu");
            return;
        }
        if (_RunSessionMenuScopeHere(sessionId, close, scope, /*fromOtherWindow*/ false))
        {
            return; // this window hosts the tab: done here
        }
        // Not hosted here. Close Tab of a session that NO window can still host keeps the old "This Session" cleanup: its
        // agent has exited and it is not a dormant tab, so the fan-out below would reach nobody — archive the record in
        // place (_ArchiveClaudeSession's dead branch: live=false, the injector and submitters dropped, persisted). A RUNNING
        // agent, or a DORMANT tab (a restored or parked tab has no process, pid 0, yet its tab exists in some window), is
        // never archived from here: that would mark closed (live=false) a session whose tab is still open elsewhere. Every
        // other scope needs the tab's window anyway.
        if (close && scope == implementation::Tab::kDeactivateScopeThisTab && _sessionRegistry)
        {
            const auto info = _sessionRegistry->GetWithoutQueue(sessionId);
            const bool agentRuns = info && info->pid != 0 && ::Agentmaster::ProcessAlive(info->pid);
            const bool dormantTab = info && info->live && !info->started && !info->external;
            if (!agentRuns && !dormantTab)
            {
                ::Agentmaster::LogNav(L"session-menu " + what + L" -> its agent has exited and no window hosts its tab: archived in place");
                _ArchiveClaudeSession(winrt::hstring{ sessionId });
                return;
            }
        }
        // Hand it to the window that hosts the tab: the session-action fan-out reaches every window, each hops to its own UI
        // thread, and only the host acts (_RemoteSessionAction -> _RunSessionMenuScopeHere). Fire-and-forget: with no host
        // anywhere (a session still binding) nothing happens, which is what the old menu did for such a session too.
        ::Agentmaster::LogNav(L"session-menu " + what + L" -> handed to the window that hosts its tab");
        ::Agentmaster::RequestSessionActionInWindows(sessionId, close ? kSessionMenuCloseAction : kSessionMenuDeactivateAction, std::to_wstring(scope), {});
    }

    // Agentmaster (session menu): the hosting window's half — see TerminalPage.h. Each scope makes exactly the call the
    // session's own tab menu makes for the same item (TerminalPage.cpp's tab event registrations, AppActionHandlers.cpp's
    // CloseTabsAfter / CloseOtherTabs), so the two menus can never act differently on one tab.
    bool TerminalPage::_RunSessionMenuScopeHere(const std::wstring& sessionId, const bool close, const int32_t scope, const bool fromOtherWindow)
    {
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return false; // not hosted here (another window's tab, or no tab anywhere) — the caller hands it on, a sink just misses
        }
        const std::wstring verbWord = close ? L"close" : L"deactivate";
        const wchar_t* const scopeWord = _SessionMenuScopeWord(scope, close);
        if (!scopeWord)
        {
            // A malformed request from another window (the router already refuses its own): nothing done, and true so that
            // the tab's own window is the last to be asked.
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[session-menu] " + ::Agentmaster::ShortId(sessionId) + L" " + verbWord + L" refused - unknown scope code " + std::to_wstring(scope) + L" (nothing done)\n");
            return true;
        }
        if (fromOtherWindow)
        {
            ::Agentmaster::LogNav(L"session-menu-remote " + verbWord + L" " + scopeWord + L" " + ::Agentmaster::ShortId(sessionId) + L" (asked from another window's card or row menu)");
        }

        if (!close)
        {
            // Deactivate ▸ — the tab menu's own dispatcher with this tab as the anchor (the scope codes ARE its codes), so
            // every rule it keeps holds here too: the focused tab leaves the screen for the Agent Manager page before its
            // control is swapped, the strip stays where it was, the folder scopes reach every window, and adopted /
            // already dormant / mid-delivery tabs are skipped and logged. Nothing asks first, so no window comes forward.
            // The two state scopes do not come this way from the session menu (the router asks in the clicked window,
            // _DeactivateStateTabsAsking); a request that still names one parks THIS window's tabs in that state, unasked.
            _DeactivateTabsFromMenu(tab, scope);
            return true;
        }

        // Close ▸ from ANOTHER window: every Close scope may ask first (the tab's close confirm, the batch confirm, the
        // folder list), and the dialog shows in THIS window, which can sit behind the one the user clicked in — so bring it
        // to the front, with the restore / foreground / SwitchToThisWindow recipe of _FocusClaudeSessionTab. The process
        // owns the foreground (the click happened in its other window), so SetForegroundWindow may hand it over. The tab is
        // NOT selected: a selection would start a dormant tab, and the scope does not ask for one.
        if (fromOtherWindow && _hostingHwnd)
        {
            const HWND hwnd = *_hostingHwnd;
            if (::IsIconic(hwnd))
            {
                ::ShowWindow(hwnd, SW_RESTORE);
            }
            ::SetForegroundWindow(hwnd);
            if (::GetForegroundWindow() != hwnd)
            {
                ::SwitchToThisWindow(hwnd, TRUE); // belt-and-braces when the shell denies the hand-off
            }
        }
        switch (scope)
        {
        case implementation::Tab::kDeactivateScopeThisTab:
            // The tab's own close (its X / "Close Tab"): the Close · ★ Favorite & Close · Cancel confirm when the cog asks
            // for one, then the archive bookkeeping that keeps the session resumable in Sessions.
            _HandleCloseTabRequested(tab);
            break;
        case implementation::Tab::kDeactivateScopeTabsBefore:
            _CloseTabsBefore(tab); // "Close tabs to the left": [0, index) through _RemoveTabs (left-most => nothing)
            break;
        case implementation::Tab::kDeactivateScopeTabsAfter:
        case implementation::Tab::kDeactivateScopeOtherTabs:
        {
            // "Close tabs to the right" / "Close other tabs": the snapshots the CloseTabsAfter / CloseOtherTabs actions
            // take, by the tab's index NOW (the strip may have changed since the menu opened). A snapshot, because
            // _RemoveTabs is asynchronous; an empty one returns before any dialog.
            uint32_t index = 0;
            if (!_tabs.IndexOf(tab, index))
            {
                // The tab is mapped but no longer in the strip (it is being torn out or moved this very moment):
                // nothing is to its right or beside it here.
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[session-menu] " + ::Agentmaster::ShortId(sessionId) + L" close " + scopeWord + L": the tab is not in this window's strip right now (nothing closed)\n");
                break;
            }
            std::vector<winrt::TerminalApp::Tab> tabsToRemove;
            if (scope == implementation::Tab::kDeactivateScopeOtherTabs && index > 0)
            {
                std::copy(begin(_tabs), begin(_tabs) + index, std::back_inserter(tabsToRemove));
            }
            if (index + 1 < _tabs.Size())
            {
                std::copy(begin(_tabs) + index + 1, end(_tabs), std::back_inserter(tabsToRemove));
            }
            _RemoveTabs(tabsToRemove);
            break;
        }
        case implementation::Tab::kDeactivateScopeAllTabs:
            _CloseAllTabs(/*favoriteFirst*/ false); // "Close all tabs": the window stays open on its Agent Manager page
            break;
        case kSessionMenuScopeFavoriteAllTabs:
            _CloseAllTabs(/*favoriteFirst*/ true); // "★ Favorite & close all tabs": star every managed session first
            break;
        case implementation::Tab::kDeactivateScopeSameFolder:
        case implementation::Tab::kDeactivateScopeOtherSameFolder:
        {
            // "Of Same Folder" / "Other of Same Folder": the folder resolved NOW from the registry, as the tab menu's own
            // handlers resolve it (the effective work dir — inferred, else the launch cwd), then the one shared confirm +
            // cross-window close. The card / row menu sends its two folder items another way (the content's
            // _CloseSessionsInFolder); this branch serves any request that names them. An empty folder closes nothing.
            const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::optional<::Agentmaster::SessionInfo>{};
            const std::wstring folder = info ? ::Agentmaster::EffectiveWorkingDir(_appSettings.tabColorMode, *info) : std::wstring{};
            const std::wstring excludeId = (scope == implementation::Tab::kDeactivateScopeOtherSameFolder) ? sessionId : std::wstring{};
            _ConfirmAndCloseClaudeSessionsInFolder(winrt::hstring{ folder }, winrt::hstring{ excludeId });
            break;
        }
        default:
            break; // unreachable: _SessionMenuScopeWord refused every other code above
        }
        return true;
    }

    // Agentmaster: fork a MANAGED session by id — the kind-aware fork shared by the WT tab's "Fork
    // session" (_DuplicateTab) AND the Triage Board / Explorer-tree "Fork session" menu, so the two can
    // never drift. Branches the conversation into a NEW, independent session (the source's transcript is
    // untouched), registered as a normal managed session ("<title> (fork)", fresh Auto Testing), opened in
    // THIS window (it reads the shared registry — no live tab needed, so the board can fork a session
    // hosted in another window into here). A source never prompted has no transcript/rollout to fork ->
    // fresh in the same dir (Rule #6). insertPosition threads tab placement (-1 == end). Returns false
    // only when `sourceId` is not a known managed session. forkedIdOut (optional, SESSIONS.md §9.14): receives the
    // NEW session's id — "" when no tab opened (the native-exe gate, a failed launch) — for the AI search's fork tool.
    // forkTurn (HOOKS.md "Interrupted turns"): Interrupted — the user's "Fork interrupted" — records the stop intent on the new
    // Claude fork (SessionInfo::stopForkedTurn, persisted) and arms the fork stop watch: the fork's tab is locked and ONE Esc goes
    // the moment the fork's claude starts the turn it continues. TakeBackAndContinue — "Fork uninterrupted" of a source whose
    // turn was STOPPED (an API error, situation B; the user's own interrupt, situation C) — takes the stop back in the source's
    // transcript before the launch, launches the fork with CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 and starts it at once
    // (_TakeBackStopForFork, _StartForkSoonAfterTakeBack). TakeBackAndInterrupt — "Fork interrupted" of an API-errored source —
    // does all of that AND arms the stop watch, so the fork's continuation is stopped with Claude Code's own interrupt in
    // place of the error. A Codex fork ignores every choice (no Claude resume to stop or continue).
    // opening (AI_TITLES.md §14): what the fork dialog gave — the title in place of "<title> (fork)", and the first message. A
    // Codex fork has no dialog and ignores it.
    bool TerminalPage::_ForkManagedSessionById(const std::wstring& sourceId, uint32_t insertPosition, const std::wstring& modelOverride, std::wstring* forkedIdOut, ::Agentmaster::ForkTurnChoice forkTurn, const ::Agentmaster::SessionOpening& opening)
    {
        if (forkedIdOut)
        {
            forkedIdOut->clear(); // every exit below that opens nothing leaves it empty
        }
        if (!_sessionRegistry || sourceId.empty())
        {
            return false;
        }
        const auto src = _sessionRegistry->Get(sourceId);
        if (!src)
        {
            return false; // not a known managed session
        }
        // POWERSHELL7.md: a fork is a start. Held = handled (true): the caller must not duplicate the tab in some other way.
        if (!_PowerShellGatePasses(L"a fork of " + ::Agentmaster::ShortId(sourceId), [weak = get_weak(), sourceId, insertPosition, modelOverride, forkTurn, opening]() {
                if (const auto self = weak.get())
                {
                    self->_ForkManagedSessionById(sourceId, insertPosition, modelOverride, nullptr, forkTurn, opening);
                }
            }))
        {
            return true;
        }
        // Nav audit BEGIN: the user forked a LIVE managed session (the WT tab "Fork session" / _DuplicateTab,
        // or the board/tree "Fork session" menu). Logs the SOURCE + kind before the launch; the matching
        // fork-managed-done names the new id. A begin with no done = a crash between the two. A launch-model
        // pick rides the line (model=<id>) so "which model did that fork start on" reads off the journey.
        ::Agentmaster::LogNav(std::wstring{ L"fork-managed-begin source=" } + ::Agentmaster::ShortId(sourceId) + (modelOverride.empty() ? std::wstring{} : (L" model=" + modelOverride)) + (src->kind == ::Agentmaster::AgentKind::Codex ? L" (codex)" : L" (claude)"));
        const std::wstring dir = src->workingDir;
        const std::wstring forkBase = !src->title.empty() ? src->title : ::Agentmaster::DeriveSessionTitle(dir);
        const std::wstring ttl = !opening.title.empty() ? opening.title : ::Agentmaster::DeriveForkTitle(forkBase); // the fork dialog's title, else bump " (fork N)" instead of stacking
        // Codex (kind-aware): sourceId is the Codex's durable HANDLE id, which has NO Claude transcript,
        // so the Claude branch below would silently spawn a fresh claude.exe in the codex's dir (wrong
        // agent). Route to the Codex launcher — it forks via `codex fork <rolloutUuid>` and rollout-gates
        // it internally (a vanished/never-prompted rollout -> a fresh codex in the same dir), so we just
        // hand it the real rollout uuid.
        if (src->kind == ::Agentmaster::AgentKind::Codex)
        {
            const std::wstring forkFrom = src->codexSessionId; // the REAL rollout uuid (the fork source)
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[fork-managed->codex] source=" + sourceId + (forkFrom.empty() ? L" (no rollout uuid -> fresh codex)" : L"") + L"\n");
            const auto forkedTab = _LaunchCodexSession(winrt::hstring{ dir }, winrt::hstring{ ttl }, std::nullopt, forkFrom, insertPosition);
            const std::wstring forkedId = forkedTab ? _ClaudeSessionForTab(forkedTab) : std::wstring{};
            // SESSION_NOTES.md §5: the fork starts with the source's note under "a fork of <source8>" (a Codex session's note is
            // keyed by its handle id, like a Claude one's). noexcept; nothing for an un-noted source or a failed launch.
            _CarryNoteIntoFork(sourceId, forkedId);
            ::Agentmaster::LogNav(L"fork-managed-done " + (forkedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(forkedId))) + L" from=" + ::Agentmaster::ShortId(sourceId) + (forkFrom.empty() ? std::wstring{ L" (codex, fresh \x2014 no rollout)" } : std::wstring{ L" (codex)" }));
            if (forkedIdOut)
            {
                *forkedIdOut = forkedId;
            }
            return true;
        }
        // Native-exe-only policy gate (auto-recovering): a Claude fork is a launch (--fork-session).
        // _LaunchClaudeSession's backstop is SILENT, so gate + prompt here to surface the install notice.
        if (!::Agentmaster::EnsureClaudeAvailable())
        {
            ::Agentmaster::LogNav(L"fork-managed-done (blocked \x2014 no native claude.exe; install prompt shown)"); // pair the BEGIN so an unpaired begin always means a crash, never the gate
            _PromptClaudeMissing();
            _FinishSessionOpening({}, opening, false, sourceId); // noexcept: what was typed in the dialog waits there for the next open
            return true; // it IS a managed Claude session — handled (refused), never naively duplicated
        }
        const std::wstring forkFrom = ::Agentmaster::ClaudeConversationExists(sourceId) ? sourceId : std::wstring{};
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[fork-managed->fork] source=" + sourceId + (forkFrom.empty() ? L" (no transcript -> fresh session)" : L"") + L"\n");
        // PENDING_INPUT.md §11 — the FORK CARRY: snapshot the source's UNSENT draft (its live box when this
        // window hosts it — the WT tab menu's case — else the observer's remembered draft) + its paste
        // journal NOW, before the launch, so the fork receives the prompt as it stood at the click. The copy
        // is keyed on the fork INTENT, not on a transcript: a never-prompted source still forks (fresh), and
        // its draft still comes along. With a first message from the fork dialog nothing is carried: that message is what
        // the fork opens with, and the source keeps its draft.
        auto carry = opening.message.empty() ? _CaptureDraftForFork(sourceId) : ForkDraftCapture{};
        // HOOKS.md "Interrupted turns", situations B and C: a fork of a source whose turn was STOPPED (an API error, the user's
        // own interrupt) whose user picked a take-back — append the take-back to the SOURCE's transcript right before the
        // launch (the fork reads the file once, at its start), and give the fork the switch that makes it continue. A
        // fresh fork (forkFrom empty: no transcript) has nothing to take back, so the take-back is skipped (no line, no
        // switch, no in-place start).
        const bool takesBack = ::Agentmaster::ForkTurnTakesBack(forkTurn) && !forkFrom.empty();
        const auto extraEnv = takesBack ? _TakeBackStopForFork(forkFrom) : std::vector<std::pair<std::wstring, std::wstring>>{};
        const std::wstring launchPrompt = _OpeningLaunchPrompt(opening);
        const auto forkedTab = _LaunchClaudeSession(winrt::hstring{ dir }, winrt::hstring{ ttl }, std::nullopt, forkFrom, insertPosition, modelOverride, launchPrompt, {}, {}, extraEnv, opening.mark);
        const std::wstring forkedId = forkedTab ? _ClaudeSessionForTab(forkedTab) : std::wstring{};
        _CarryDraftIntoFork(sourceId, forkedId, std::move(carry)); // a no-op for an empty draft / a failed launch
        // SESSION_NOTES.md §5: and the source's note, under "a fork of <source8>" (noexcept; nothing for an un-noted source or a
        // failed launch). Every fork menu of the app ends here or in _ForkSessionFromDisk.
        _CarryNoteIntoFork(sourceId, forkedId);
        // HOOKS.md "Interrupted turns": "Fork interrupted" (a running source's turn — Interrupted; an API-errored one —
        // TakeBackAndInterrupt) — persist the intent, then watch the fork (a fresh fork — no source transcript — continues
        // nothing, and its watch simply ends once the fork idles with its box up). Armed BEFORE the in-place start below, so
        // the watch's lock is on the tab before the continued turn can produce output.
        if (::Agentmaster::ForkTurnArmsStopWatch(forkTurn) && !forkedId.empty())
        {
            _sessionRegistry->Update(forkedId, [](::Agentmaster::SessionInfo& s) { s.stopForkedTurn = true; });
            _ArmForkTurnStop(forkedId, L"fork");
        }
        if (takesBack)
        {
            _StartForkSoonAfterTakeBack(forkedId); // the turn goes on now, while the source's file still carries the take-back
        }
        // AI_TITLES.md §14: a title nobody chose is open, and the fork's first prompt names it — knowing what it was forked from.
        // Then what the dialog gave besides the title (after the watch above is armed: the message waits for it). noexcept both.
        if (opening.mark == ::Agentmaster::LaunchTitleMark::Open && !forkedId.empty())
        {
            ::Agentmaster::NoteForkForAiSessionTitle(forkedId, sourceId, src->title);
        }
        _FinishSessionOpening(forkedId, opening, !launchPrompt.empty(), sourceId);
        ::Agentmaster::LogNav(L"fork-managed-done " + (forkedId.empty() ? std::wstring{ L"(no tab \x2014 launch skipped/failed)" } : (L"new=" + ::Agentmaster::ShortId(forkedId))) + L" from=" + ::Agentmaster::ShortId(sourceId) + (forkFrom.empty() ? std::wstring{ L" (fresh \x2014 no transcript)" } : std::wstring{}) + ::Agentmaster::ForkTurnNavSuffix(forkTurn, takesBack));
        if (forkedIdOut)
        {
            *forkedIdOut = forkedId;
        }
        return true;
    }

    // Agentmaster (cross-window move): a Claude tab is being MOVED to another window — NOT closed.
    // Both the tear-out paths (_onTabDroppedOutside / a tab-strip drag onto another window, both via
    // _sendDraggedTabToWindow) and the moveTab action with a window target (_MoveTab) transfer the
    // tab's LIVE ConPTY content to a different TerminalPage in THIS same process: BuildStartupKind::
    // Content serializes only a ContentId, and the destination re-attaches the SAME ITerminalConnection
    // via the process-wide ContentManager — so the session keeps running on the same claude.exe; only
    // the hosting window changes. Those paths call _RemoveTab directly, bypassing the archive seam
    // (_HandleCloseTabRequested), so without this the moved session's entry LEAKS in this window's
    // _claudeTabs. When this window later tears down, _ArchiveWindowSessionsOnTeardown would then flip
    // that record live=false and clear its injector — severing (and possibly killing) a session that is
    // now alive in ANOTHER window.
    //
    // So evict this window's per-window binding (the _claudeTabs entry + the per-tab overlay) — but
    // deliberately leave the injector and the live flag ALONE: the injector lambda holds the strong ref
    // that keeps the ConptyConnection (hence claude.exe) alive across the move and keeps the session
    // drivable in the gap, and the session is not closing. The destination window correlates by
    // WT_SESSION (stable across the move) and RE-HOMES it on its next _ObserverProbe tick (re-points the
    // injector to its own tab + recreates the local binding + overlay — see the HasInjector branch in
    // _ObserverProbe). A non-Claude tab (a plain pwsh/cmd tab, Settings) reverse-looks-up to no
    // session and is left untouched.
    void TerminalPage::_DetachClaudeTabForMove(const winrt::com_ptr<Tab>& tab)
    {
        if (!tab || _claudeTabs.empty())
        {
            return;
        }
        const auto projected = tab.try_as<winrt::TerminalApp::Tab>();
        const std::wstring id = projected ? _ClaudeSessionForTab(projected) : std::wstring{};
        if (id.empty())
        {
            return; // not a Claude session tab -> nothing to detach
        }
        // Clear the overlay element out of the moving content's slot so the destination doesn't render a
        // stale, no-longer-updating badge until adoption re-attaches a fresh one. Safe here: the content
        // is still in this tab and on this UI thread (we run before _DetachTabFromWindow). Mirrors the
        // first-terminal-pane walk in _AttachClaudeOverlay (one session per tab); clearing a pane that
        // never had an overlay is a no-op.
        if (const auto rootPane = tab->GetRootPane())
        {
            rootPane->WalkTree([](auto&& pane) {
                if (const auto content = pane->GetContent())
                {
                    if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                    {
                        if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(term))
                        {
                            impl->SetAgentOverlay(nullptr);
                        }
                    }
                }
            });
        }
        _claudeOverlays.erase(id); // releases the overlay com_ptr -> detaches its registry observer
        _deferredOverlays.erase(id); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
        _claudeTabs.erase(id); // drop the per-window binding; the injector + live flag stay untouched
        _agentNotifyLastState.erase(id); // System notifications: drop the toast track with the binding (the destination window re-tracks; a stale prev==Running here could phantom-fire if the tab later moved back)
        _agentNotifyRunningSinceMs.erase(id);
        _agentToastHeld.erase(id); // + the held/shown toast state (same rationale — the destination window owns the session's toasts now)
        _agentToastLastShownMs.erase(id);
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[move-out] " + id + L" (Claude tab leaving this window; binding kept alive for the destination)\n");
        // Nav audit (beside [move-out]): the user dragged/moved this managed tab to ANOTHER window — its
        // session changes host window, so the nav trail records that it LEFT here (the destination re-homes
        // it on its next observer probe; this window's binding is evicted, injector + live flag kept).
        ::Agentmaster::LogNav(L"move-out " + ::Agentmaster::ShortId(id) + L" (tab moved to another window)");
    }

    // Agentmaster (cross-window move, pane-level): a single PANE is being moved to another window (the
    // movePane action with a window target, _MovePane). Unlike a whole-tab move the hosting tab may
    // SURVIVE — it keeps its other panes — so we must evict the per-window binding ONLY when the LEAVING
    // pane is the one the session is bound to: the tab's first terminal pane, which is what
    // _ObserverProbe / _AttachClaudeOverlay correlate to (one session per tab). If a sibling pane (a
    // pwsh split, or a non-terminal pane) is what's moving, the session stays put and we do nothing.
    // As with _DetachClaudeTabForMove the injector + live flag are left intact — the live connection
    // moves with the pane (same claude.exe; the destination re-homes it by WT_SESSION on its next probe)
    // — only THIS window's _claudeTabs + overlay binding is dropped. The pane is still attached and on
    // this UI thread here (we run before _DetachPaneFromWindow / DetachPane).
    void TerminalPage::_DetachClaudePaneForMove(const winrt::com_ptr<Tab>& tab, const std::shared_ptr<Pane>& movingPane)
    {
        if (!tab || !movingPane || _claudeTabs.empty())
        {
            return;
        }
        const auto projected = tab.try_as<winrt::TerminalApp::Tab>();
        const std::wstring id = projected ? _ClaudeSessionForTab(projected) : std::wstring{};
        if (id.empty())
        {
            return; // this tab hosts no managed session -> nothing to detach
        }
        // The terminal connection behind a pane (null if it is not a terminal pane).
        const auto connOf = [](auto&& pane) -> TerminalConnection::ITerminalConnection {
            if (const auto content = pane->GetContent())
            {
                if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
                {
                    if (const auto ctrl = term.GetTermControl())
                    {
                        return ctrl.Connection();
                    }
                }
            }
            return nullptr;
        };
        const auto movingConn = connOf(movingPane);
        if (!movingConn)
        {
            return; // moving a non-terminal pane -> the session's pane stays in this tab
        }
        // The tab's FIRST terminal pane is the one the session is bound to (the bind walks the pane tree
        // and takes the first TerminalPaneContent). A connection's SessionId is unique per pane, so
        // equality here means the moving pane IS that bound pane.
        TerminalConnection::ITerminalConnection firstConn{ nullptr };
        if (const auto rootPane = tab->GetRootPane())
        {
            rootPane->WalkTree([&](auto&& pane) {
                if (firstConn)
                {
                    return;
                }
                if (const auto c = connOf(pane))
                {
                    firstConn = c;
                }
            });
        }
        if (!firstConn || movingConn.SessionId() != firstConn.SessionId())
        {
            return; // a sibling (non-session) terminal pane is moving -> leave the binding intact
        }
        // The session's pane is leaving this window. Clear its overlay element from the moving pane's
        // slot so the destination doesn't render a stale, no-longer-updating badge until it re-attaches.
        if (const auto content = movingPane->GetContent())
        {
            if (const auto term = content.try_as<TerminalApp::TerminalPaneContent>())
            {
                if (const auto impl = winrt::get_self<implementation::TerminalPaneContent>(term))
                {
                    impl->SetAgentOverlay(nullptr);
                }
            }
        }
        _claudeOverlays.erase(id); // releases the overlay com_ptr -> detaches its registry observer
        _deferredOverlays.erase(id); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
        _claudeTabs.erase(id); // drop the per-window binding; the injector + live flag stay untouched
        _agentNotifyLastState.erase(id); // System notifications: drop the toast track with the binding (the move-out twin above)
        _agentNotifyRunningSinceMs.erase(id);
        _agentToastHeld.erase(id); // + the held/shown toast state (the move-out twin above)
        _agentToastLastShownMs.erase(id);
        ::Agentmaster::AppendStateLog(L"hooks.log", L"[move-out-pane] " + id + L" (Claude pane leaving this window; binding kept alive for the destination)\n");
    }

    // Agentmaster (Rule #11): pin a Claude tab's title from a registry-driven source — rename,
    // restore, smart-naming, bind, or the cross-window registry-observer push. Tab::SetTabText
    // synchronously raises PropertyChanged("Title") -> TerminalPage::_UpdateTitle ->
    // _SyncClaudeTitleFromTab on the SAME call stack, which would normally mirror the tab text
    // back into the registry. That reverse mirror must fire ONLY for a genuine USER tab rename,
    // never for our own programmatic pin: the _pinningClaudeTabTitle latch makes the re-entrant
    // _SyncClaudeTitleFromTab a no-op for the duration of this SetTabText. Without it, a title the
    // async registry observer captured at notify-time can go stale (the registry advanced), the
    // pin writes that stale value back, and the registry<->tab directions ping-pong forever —
    // the observed /clear symptom: the tab title swapping between the new "Agentmaster" and the
    // old conversation's "am master" while [Unknown] notify lines flooded hooks.log (a re-home
    // writes the title twice in quick succession, seeding two distinct in-flight values).
    void TerminalPage::_SetClaudeTabTextPinned(const winrt::com_ptr<Tab>& tabImpl, const winrt::hstring& title)
    {
        if (!tabImpl)
        {
            return;
        }
        _pinningClaudeTabTitle = true;
        const auto resetPin = wil::scope_exit([this]() noexcept { _pinningClaudeTabTitle = false; });
        tabImpl->SetTabText(title);
    }

    // Agentmaster: rename a Claude session from the Manager's Explorer Tree (or a Triage-Board
    // card's menu — same editor). A session's title is ONE value — the Explorer-tree name, the
    // persisted SessionInfo.title, and the WT tab title.
    // Write it to the shared registry (which persists it via the autosave-on-change observer and
    // refreshes every window's Triage Board / Explorer Tree / Auto Testing) and, when THIS window
    // hosts the session's tab, retitle the tab strip to match. A session hosted in ANOTHER window
    // is retitled there by that window's registry observer (_SyncClaudeTabTitleFromRegistry rides
    // the tab-dot push), so the rename lands on the right tab no matter which window ran it. The
    // tab's own rename path mirrors the other direction (_SyncClaudeTitleFromTab); the SetTabText
    // below re-enters it once and settles immediately (the registry title already equals the new
    // text).
    void TerminalPage::_RenameClaudeSession(winrt::hstring sessionId, winrt::hstring title)
    {
        if (!_sessionRegistry)
        {
            return;
        }
        const std::wstring id{ sessionId };
        const std::wstring name{ title };
        ::Agentmaster::LogNav(L"rename " + ::Agentmaster::ShortId(id) + L" -> \"" + name.substr(0, 80) + L"\"");
        _sessionRegistry->Update(id, [&name](::Agentmaster::SessionInfo& s) { s.title = name; });

        const auto it = _claudeTabs.find(id);
        if (const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr)
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                _SetClaudeTabTextPinned(impl, title); // pinned: don't bounce back into the tab->registry mirror
            }
        }
    }

    // Agentmaster (AI_TITLES.md §13): see TerminalPage.h.
    void TerminalPage::_RenameSessionAutomatically(const std::wstring& sessionId, std::wstring_view where, const ::Agentmaster::AiRetitleOnDisk* onDisk) noexcept
    {
        if (sessionId.empty())
        {
            return;
        }
        try
        {
            const std::wstring tag = L"rename automatically " + ::Agentmaster::ShortId(sessionId);
            ::Agentmaster::LogNav(tag + L" (" + std::wstring{ where } + L")");
            if (!::Agentmaster::EnsureClaudeAvailable())
            {
                // The one failure said on screen: nothing Agentmaster does with Claude works until it is fixed, and every other
                // Claude action says so the same way.
                ::Agentmaster::LogNav(tag + L" -> no claude.exe");
                _PromptClaudeMissing();
                return;
            }
            ::Agentmaster::AiRetitleRequest request;
            request.sessionId = sessionId;
            request.nameAtFirstPrompt = true; // the user asked for a name for THIS session: with nothing to read yet, its first prompt gives it
            if (onDisk)
            {
                request.onDisk = *onDisk;
            }
            // No callback: the title says how it went (it changed, or it did not), and the titler logs every ending with its reason.
            switch (::Agentmaster::RequestAiRetitle(std::move(request), {}))
            {
            case ::Agentmaster::AiRetitleStart::Queued:
                break; // the title pulses from the listener's call on (_OnAiRetitleChanged)
            case ::Agentmaster::AiRetitleStart::AlreadyRunning:
                ::Agentmaster::LogNav(tag + L" -> one is on its way already"); // the menus gray the item; another window's click can still race it
                break;
            case ::Agentmaster::AiRetitleStart::QueueFull:
            case ::Agentmaster::AiRetitleStart::Unavailable:
            default:
                ::Agentmaster::LogNav(tag + L" -> refused (the titles' queue is full, or it is not running)");
                break;
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_RenameSessionAutomatically"); // Rule #18. Recovery: the session keeps its title
        }
    }

    // Agentmaster (AI_TITLES.md §13): see TerminalPage.h. The set of sessions being renamed is read here, never taken from the
    // call: a job that ends within milliseconds can overtake the call that announced its start.
    void TerminalPage::_OnAiRetitleChanged(const std::wstring& sessionId) noexcept
    {
        const bool writing = ::Agentmaster::AiRetitleInProgress(sessionId); // noexcept
        // One surface at a time, each contained: the pulse of one must end whatever another's update throws (Rule #18).
        const auto contained = [](const wchar_t* what, const auto& update) noexcept {
            try
            {
                update();
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(what);
            }
        };
        if (!writing)
        {
            // The registry already carries the new title, and its own hop re-pins the tab — a moment before or after this one.
            // Pinned here too, so the title never rests on the old name between the two. A no-op when it is pinned already.
            contained(L"_OnAiRetitleChanged: the tab's title", [&]() { _SyncClaudeTabTitleFromRegistry(sessionId); });
        }
        _ApplyAiRetitlePulses(); // noexcept
        contained(L"_OnAiRetitleChanged: the side panel", [&]() { _SidePanelNoteRetitle(sessionId, writing); });
        contained(L"_OnAiRetitleChanged: the Sessions page", [&]() { _SessionsNoteRetitle(sessionId, writing); });
    }

    // Agentmaster (AI_TITLES.md §13): see TerminalPage.h.
    void TerminalPage::_ApplyAiRetitlePulses() noexcept
    {
        try
        {
            const auto writing = ::Agentmaster::AiRetitlesInProgress(); // sorted
            // The ended ones first: a tab that moved on to another conversation can be under two sessions here, and the start
            // below must have the last word on it.
            for (auto it = _aiRetitlePulsingTabs.begin(); it != _aiRetitlePulsingTabs.end();)
            {
                if (std::binary_search(writing.begin(), writing.end(), it->first))
                {
                    ++it;
                    continue;
                }
                if (const auto tab = it->second.get())
                {
                    if (const auto impl = _GetTabImpl(tab))
                    {
                        impl->SetAgentTitleWriting(false); // noexcept
                    }
                }
                it = _aiRetitlePulsingTabs.erase(it);
            }
            for (const auto& id : writing)
            {
                const auto hosted = _claudeTabs.find(id);
                const auto tab = hosted != _claudeTabs.end() ? hosted->second.get() : nullptr;
                if (!tab)
                {
                    continue; // another window's session, or one with no tab
                }
                if (const auto impl = _GetTabImpl(tab))
                {
                    // Remembered BEFORE it pulses: a pulse nobody remembers would never be stopped. For the same reason a tab that
                    // hosted this session until a moment ago (the session was opened in another one meanwhile) is stopped as it
                    // gives up its place here.
                    auto& pulsing = _aiRetitlePulsingTabs[id];
                    if (const auto before = pulsing.get(); before && before != tab)
                    {
                        if (const auto beforeImpl = _GetTabImpl(before))
                        {
                            beforeImpl->SetAgentTitleWriting(false); // noexcept
                        }
                    }
                    pulsing = hosted->second;
                    impl->SetAgentTitleWriting(true); // noexcept
                }
            }
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_ApplyAiRetitlePulses"); // Rule #18. Recovery: the next retitle's call corrects it
        }
    }

    // Agentmaster: the reverse direction — a Claude TAB was renamed (the header double-click, the
    // right-click "Rename Tab", or the renameTab action; all funnel through Tab::SetTabText ->
    // PropertyChanged("Title") -> _UpdateTitle -> here). Mirror the tab's text into the session's
    // title so the Explorer-tree name and the persisted record track the tab. Because every Claude
    // tab is pinned to its managed name at launch, a non-empty runtime tab text that differs from
    // the registry title can only be a user rename; an emptied one (a bare renameTab / ResetTabText)
    // is re-pinned so the tab never falls back to claude's volatile OSC title and diverges.
    void TerminalPage::_SyncClaudeTitleFromTab(const TerminalApp::Tab& tab)
    {
        if (!_sessionRegistry || _pinningClaudeTabTitle)
        {
            // _pinningClaudeTabTitle: WE are pinning this tab's title from the registry side
            // (rename / restore / bind / cross-window push). Tab::SetTabText re-enters us
            // synchronously; suppressing the write-back here is what stops the registry<->tab
            // ping-pong (the /clear title-swap + [Unknown] flood). A genuine USER tab rename
            // arrives with the latch CLEAR and still mirrors into the registry below.
            return;
        }
        const auto id = _ClaudeSessionForTab(tab);
        if (id.empty())
        {
            return; // not a Claude session tab (or not yet mapped) -> nothing to sync
        }
        const auto impl = _GetTabImpl(tab);
        if (!impl)
        {
            return;
        }
        // Trim surrounding whitespace/newlines, MATCHING the Manager's _CommitRename so both rename
        // entry points (the WT tab header / renameTab action here; the Explorer-tree editor there)
        // store the same normalized title. (Internal newlines — paste only — are left as-is, exactly
        // like _CommitRename; the Manager collapses them for display via OneLine.)
        const std::wstring raw{ impl->GetTabText() };
        const auto firstNonWs = raw.find_first_not_of(L" \t\r\n");
        const std::wstring text = (firstNonWs == std::wstring::npos) ?
                                      std::wstring{} :
                                      raw.substr(firstNonWs, raw.find_last_not_of(L" \t\r\n") - firstNonWs + 1);
        const auto info = _sessionRegistry->Get(id);
        if (text.empty())
        {
            // Override cleared (ResetTabText) OR a blank / whitespace-only rename -> re-pin the managed
            // name; never let a session's title go empty (Rule #11). Pinned, so the re-entrant
            // _SyncClaudeTitleFromTab is a no-op (the latch), never a write-back.
            if (info && !info->title.empty())
            {
                _SetClaudeTabTextPinned(impl, winrt::hstring{ info->title });
            }
            return;
        }
        // Persist the trimmed title only when it actually changed (a no-op Update would still churn the
        // observer / persist / UI). A null info (no record yet) makes the Update a no-op anyway.
        if (!info || info->title != text)
        {
            // Nav audit: a genuine USER rename via the TAB STRIP (double-click header / "Rename Tab" /
            // renameTab action) — the other rename entry point beside the Explorer/Manager _RenameClaudeSession.
            // Only the real change is logged (the latch + this equality guard drop programmatic re-pins).
            ::Agentmaster::LogNav(L"rename " + ::Agentmaster::ShortId(id) + L" -> \"" + text.substr(0, 80) + L"\" (tab strip)");
            _sessionRegistry->Update(id, [&text](::Agentmaster::SessionInfo& s) { s.title = text; });
        }
        // If the user typed surrounding whitespace, normalize the tab strip to the trimmed value we
        // stored, so the tab and the Explorer/board name agree (one-title rule). Pinned -> no loop.
        if (raw != text)
        {
            _SetClaudeTabTextPinned(impl, winrt::hstring{ text });
        }
    }

    // Agentmaster (cross-window rename; Rule #11): the registry-observer reaction (bounced to this
    // window's UI thread by the engine-init observer, riding the same hop as the tab dot). When the
    // session's ONE title changes anywhere — an Explorer-tree/board-card rename in ANOTHER window,
    // a restore, the smart-naming, a bind/re-home — the window actually HOSTING the tab re-pins it
    // here. A session this window doesn't host is a cheap map-miss no-op (every window's observer
    // sees every fleet event).
    //
    // The title is read FRESH from the registry, never taken from the observer callback (which
    // captured it at notify-time and may be stale by the time this coalesced UI-thread hop runs).
    // Applying a stale value is what seeded the registry<->tab ping-pong on /clear: the re-home
    // wrote the title twice in quick succession, so two callbacks each carried a different captured
    // title and kept reverting one another. Reading fresh + pinning through _SetClaudeTabTextPinned
    // (the latch, so the synchronous _SyncClaudeTitleFromTab re-entry never writes back) makes every
    // queued push converge on the same latest value and stop.
    void TerminalPage::_SyncClaudeTabTitleFromRegistry(const std::wstring& sessionId)
    {
        if (!_sessionRegistry)
        {
            return;
        }
        const auto it = _claudeTabs.find(sessionId);
        const auto tab = (it != _claudeTabs.end()) ? it->second.get() : nullptr;
        if (!tab)
        {
            return; // not hosted here — every window's observer fires for every fleet event
        }
        const auto info = _sessionRegistry->Get(sessionId);
        if (!info || info->title.empty())
        {
            return; // never clear a pinned tab title from the registry side (the pin re-asserts on empty)
        }
        if (const auto impl = _GetTabImpl(tab))
        {
            if (std::wstring{ impl->GetTabText() } != info->title)
            {
                _SetClaudeTabTextPinned(impl, winrt::hstring{ info->title });
            }
        }
    }

    // Agentmaster: paint a Claude tab from its working directory's PERMANENT color — the persisted
    // color for the dir (user pick OR a previously-dealt auto color), else a fresh collision-free auto
    // color claimed from the dir's seeded probe sequence (avoiding colors other folders hold; on a full
    // palette it resets + reuses, avoiding colors open tabs are actively showing) which AssignDirAutoColor
    // then PERSISTS — so the folder keeps the same color across tabs/windows/restarts (Rule #12).
    // SetRuntimeTabColor re-enters _OnClaudeTabColorChanged once, which settles immediately (the color is
    // already the dir's persisted color, so the de-dupe no-ops), so this never loops.
    void TerminalPage::_ApplyDirColorToTab(const TerminalApp::Tab& tab, const std::wstring& dir)
    {
        auto hex = ::Agentmaster::GetDirColor(dir);
        if (!hex)
        {
            // The currently-open dirs (across all windows — the registry is process-wide) whose colors
            // an auto pick must avoid. Archived (non-live) sessions don't show, so they don't count.
            // Mode-aware key (tab color modes): an INFERRING open session (the Inferred mode, or a
            // home-dir launch in any mode — SessionInfersWorkingDir) "shows"
            // its INFERRED dir's color, so that is the key the avoid-set must carry (SessionColorKeyDir
            // == plain workingDir for the deliberately-chosen cwds of the default mode).
            std::vector<std::wstring> openDirKeys;
            if (_sessionRegistry)
            {
                for (const auto& s : _sessionRegistry->Snapshot())
                {
                    if (s.live)
                    {
                        openDirKeys.push_back(::Agentmaster::NormDirKey(::Agentmaster::SessionColorKeyDir(_appSettings.tabColorMode, s)));
                    }
                }
            }
            hex = ::Agentmaster::AssignDirAutoColor(dir, openDirKeys); // collision-free; not persisted
        }
        if (const auto color = ClaudeHexToColor(*hex))
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                impl->SetRuntimeTabColor(*color);
            }
        }
    }

    // Agentmaster (tab color modes): THE mode-aware paint seam — every managed-tab launch / restore /
    // bind routes through here instead of calling _ApplyDirColorToTab directly, so the ONE global
    // AppSettings::tabColorMode decides how the tab is colored:
    //   * WorkingDirectory (default) — the classic Rule-#12 per-dir paint, verbatim.
    //   * InferredWorkingDirectory — the same per-dir machinery, but KEYED by the session's inferred
    //     working dir once one exists (SessionColorKeyDir; until then the launch cwd — identical to
    //     the default mode, so a fresh session never flashes an interim color). A session LAUNCHED
    //     in the user's home dir (%USERPROFILE% — the default launch dir) gets this inferred keying
    //     in EVERY dir-keyed mode, not just this one (the SessionInfersWorkingDir forcing: its cwd
    //     is meaningless, so it keys by where it actually works).
    //   * Individual — the session's OWN persisted color (SessionInfo::tabColorHex); a session with
    //     none yet is DEALT one collision-free against the other OPEN sessions' colors
    //     (ChooseSessionAutoColor) and the pick is persisted on the record FIRST (registry Update ->
    //     sessions.json autosave) so the synchronous _OnClaudeTabColorChanged re-entry the paint
    //     triggers sees it already stored and no-ops (the same settle-immediately contract the dir
    //     paint has vs GetDirColor).
    //   * NoColor ("Remove colors") — the tab wears NOTHING: any painted runtime color is RESET and
    //     "Change tab color" is disabled on the tab (SetColorPickerEnabled). The persisted colors
    //     (dir-colors.json / tabColorHex) are deliberately untouched — the reset's synchronous
    //     _OnClaudeTabColorChanged re-entry is swallowed by that handler's NoColor guard, so nothing
    //     is dropped and switching back to a colored mode restores exactly the prior colors.
    // Managed session tabs only (the Agent Manager is a page, never a tab, and wears no tab color).
    void TerminalPage::_ApplySessionTabColor(const TerminalApp::Tab& tab, const std::wstring& sessionId, const std::wstring& dir)
    {
        if (!tab)
        {
            return;
        }
        const auto mode = _appSettings.tabColorMode;
        if (const auto impl = _GetTabImpl(tab))
        {
            // The color picker follows the mode on every (re)paint — disabled under NoColor, re-armed
            // the moment a colored mode repaints the fleet (_ReapplyManagedTabColors on cog Save /
            // cross-window broadcast). Managed tabs only — shell tabs never route through here.
            impl->SetColorPickerEnabled(mode != ::Agentmaster::TabColorMode::NoColor);
            if (mode == ::Agentmaster::TabColorMode::NoColor)
            {
                // A MANAGED tab's color is mode-derived (dir-colors.json / tabColorHex — never
                // lost), so it is plain-RESET, not parked. Drop any stale PARKED color first — a
                // tab suspended as a SHELL tab that later became managed (a '+'-tab claude bound
                // mid-mode) must not resurrect that ancient park in a future persistence fold
                // (GetPersistableTabColor / BuildStartupActions prefer runtime, but a later NoColor
                // reset would empty runtime and expose it). The restore-then-reset order nets
                // colorless with the park cleared; the reset's TabColorChanged re-entry parks
                // nothing (runtime already empty when it fires).
                impl->SetTabColorSuspended(false);
                impl->ResetRuntimeTabColor(); // shed any painted color; persisted colors stay (the chokepoint guard)
                return;
            }
        }
        if (mode == ::Agentmaster::TabColorMode::Individual && _sessionRegistry)
        {
            const auto info = _sessionRegistry->Get(sessionId);
            std::wstring hex = info ? info->tabColorHex : std::wstring{};
            if (hex.empty())
            {
                // Deal this session its own color: avoid every color another OPEN session already
                // wears (both as "assigned" and as "actively shown" — for sessions the two sets
                // coincide, unlike folders, where closed dirs keep palette slots).
                std::vector<std::pair<std::wstring, std::wstring>> liveColors;
                std::unordered_set<std::wstring> activeColors;
                for (const auto& s : _sessionRegistry->Snapshot())
                {
                    if (s.live && s.id != sessionId && !s.tabColorHex.empty())
                    {
                        liveColors.emplace_back(s.id, s.tabColorHex);
                        activeColors.insert(s.tabColorHex);
                    }
                }
                hex = ::Agentmaster::ChooseSessionAutoColor(sessionId, liveColors, activeColors);
                // Persist BEFORE painting: SetRuntimeTabColor synchronously re-enters
                // _OnClaudeTabColorChanged, whose Individual branch compares against the stored
                // tabColorHex — already equal, so it settles without a spurious "user pick" write.
                _sessionRegistry->Update(sessionId, [&hex](::Agentmaster::SessionInfo& s) { s.tabColorHex = hex; });
            }
            if (const auto color = ClaudeHexToColor(hex))
            {
                if (const auto impl = _GetTabImpl(tab))
                {
                    impl->SetRuntimeTabColor(*color);
                }
            }
            return;
        }
        // Dir-keyed modes: the classic paint, keyed by the mode's color-key dir — the cwd, or the
        // inferred dir while the session INFERS (the Inferred mode, or a HOME-DIR launch in any mode,
        // the SessionInfersWorkingDir forcing), then canonicalized so a git WORKTREE keys its MAIN
        // repo's color. Route through SessionColorKeyDir — the SAME resolver the avoid-set/fan-out
        // and ResolveSessionColorHex's board/chip/pending surfaces use — so the painted tab and its
        // cards can never disagree. No registry/info (rare) falls back to the raw dir passed in.
        std::wstring keyDir = dir;
        if (_sessionRegistry)
        {
            if (const auto info = _sessionRegistry->Get(sessionId))
            {
                keyDir = ::Agentmaster::SessionColorKeyDir(mode, *info);
            }
        }
        _ApplyDirColorToTab(tab, keyDir);
    }

    // Agentmaster (tab color modes): repaint every managed tab THIS window hosts per the CURRENT
    // AppSettings::tabColorMode — the live-apply half of the cog's "Tab coloring" dropdown (called
    // from the settings Save handler + _ApplyBroadcastSettings, so a mode change recolors every
    // window's tabs immediately, the _RefreshFlashRingBrush idiom). Each paint settles: the mode's
    // color is already persisted (or is dealt+persisted first), so the synchronous
    // _OnClaudeTabColorChanged re-entries all no-op. Board cards / Sessions chips re-resolve on
    // their own next rebuild (ApplyExternalSettings ends in _Refresh()).
    // NoColor ("Remove colors") is STRIP-WIDE, so a sweep over ALL tabs runs first: "no tab is
    // colored" includes the tabs the managed loop can't see — an ex-claude pwsh tab still wearing
    // the dir paint its exited session left (archived sessions leave _claudeTabs, the tab lives
    // on), a user-colored shell tab, and a restored shell tab whose actionsJson replayed a setColor.
    // Entering the mode SUSPENDS each
    // one's runtime color (parked on the tab — persistence still records it via
    // GetPersistableTabColor / BuildStartupActions, nothing voided) and disables the color picker
    // on every tab; leaving restores every parked color and re-arms the picker. Managed session
    // tabs are deliberately NOT parked — their color is MODE-DERIVED (dir-colors.json /
    // tabColorHex, never lost), so the mode dispatch below resets/repaints them instead.
    void TerminalPage::_ReapplyManagedTabColors()
    {
        const bool noColor = _appSettings.tabColorMode == ::Agentmaster::TabColorMode::NoColor;
        for (const auto& tab : _tabs)
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                impl->SetColorPickerEnabled(!noColor);
                if (_ClaudeSessionForTab(tab).empty()) // non-managed only; managed tabs repaint below
                {
                    impl->SetTabColorSuspended(noColor);
                }
            }
        }
        if (!_sessionRegistry || _claudeTabs.empty())
        {
            return;
        }
        std::vector<std::wstring> ids;
        ids.reserve(_claudeTabs.size());
        for (const auto& [id, weakTab] : _claudeTabs)
        {
            ids.push_back(id);
        }
        for (const auto& id : ids)
        {
            const auto info = _sessionRegistry->Get(id);
            if (!info)
            {
                continue;
            }
            TerminalApp::Tab tab{ nullptr };
            if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
            {
                tab = it->second.get();
            }
            if (tab)
            {
                _ApplySessionTabColor(tab, id, info->workingDir);
            }
            // Mirror the (possibly changed) mode into the session's linked overlay too — its subline /
            // Open Path / Copy Path resolve the EFFECTIVE work dir through it, so a mode flip re-renders
            // the badge onto the same dir story the tab color just repainted to (a no-op when unchanged).
            // The model-family list rides the same broadcast (row 1's model shortener; a no-op when
            // unchanged, like the mode).
            if (const auto ovIt = _claudeOverlays.find(id); ovIt != _claudeOverlays.end() && ovIt->second)
            {
                ovIt->second->SetTabColorMode(static_cast<int>(_appSettings.tabColorMode));
                ovIt->second->SetModelFamilies(_appSettings.modelFamilies);
            }
        }
    }

    // Agentmaster: recolor every live Claude tab whose session shares `dir` (filesystem-aware match)
    // to `colorHex`, or reset them when nullopt. Fans a user's color change across the directory.
    // Mode-aware (tab color modes): a session matches by its color-KEY dir — the plain workingDir in
    // the default mode, the INFERRED dir while the session infers (the Inferred mode, or a home-dir
    // launch in any mode — SessionInfersWorkingDir) —
    // so a user pick fans out to exactly the tabs that genuinely share the picked color's key. Never
    // called in Individual mode (its _OnClaudeTabColorChanged branch has no fan-out).
    void TerminalPage::_ApplyDirColorToTabs(const std::wstring& dir, const std::optional<std::wstring>& colorHex)
    {
        if (!_sessionRegistry)
        {
            return;
        }
        std::optional<winrt::Windows::UI::Color> color;
        if (colorHex)
        {
            color = ClaudeHexToColor(*colorHex);
        }
        const std::wstring key = ::Agentmaster::NormDirKey(dir);
        for (const auto& [sid, weakTab] : _claudeTabs)
        {
            const auto info = _sessionRegistry->Get(sid);
            if (!info || ::Agentmaster::NormDirKey(::Agentmaster::SessionColorKeyDir(_appSettings.tabColorMode, *info)) != key)
            {
                continue;
            }
            if (const auto t = weakTab.get())
            {
                if (const auto impl = _GetTabImpl(t))
                {
                    if (color)
                    {
                        impl->SetRuntimeTabColor(*color);
                    }
                    else
                    {
                        impl->ResetRuntimeTabColor();
                    }
                }
            }
        }
    }

    // Agentmaster: the user changed a Claude tab's color (color picker / setTabColor action ->
    // Tab::SetRuntimeTabColor/Reset -> TabColorChanged -> here). Color is ONE value per working
    // directory: persist it for the dir (permanently) and fan it out to every live tab in that dir.
    // The de-dupe vs the persisted color makes our OWN writes no-ops (no loop): both a user pick's
    // fan-out and our launch-time auto paint already match the persisted color (AssignDirAutoColor
    // persisted it), so only a genuine NEW user pick gets through to a re-persist + re-fan.
    void TerminalPage::_OnClaudeTabColorChanged(const TerminalApp::Tab& tab)
    {
        // Tab color modes — NoColor ("Remove colors"): NO tab wears a color — not just managed
        // ones — and this event (wired for EVERY tab) is the one chokepoint all color writes
        // funnel through. Whatever just landed on ANY tab — a restored shell tab's replayed
        // setColor action, a stray setTabColor keybinding, a torn-out tab recreated in this
        // window — is immediately SUSPENDED: the visual is shed while the value stays PARKED on
        // the tab (Tab::_suspendedTabColor), so persistence — a shell tab's actionsJson via
        // BuildStartupActions' fold — still records it and leaving the mode restores it. Nothing
        // is read from or written to dir-colors.json / tabColorHex here, so the one-color-per-key
        // maps survive the mode verbatim (the whole point — switching back restores exactly the
        // prior colors). Loop-safe: SetTabColorSuspended raises no TabColorChanged, and
        // re-suspending a colorless/parked tab is a no-op (our own ResetRuntimeTabColor repaints
        // land here with nothing left to park). (The pinned Manager tab's per-window color that
        // this block and the next once special-cased is gone with the tab — the Agent Manager is a
        // page behind the Home button, and pages wear no tab color.)
        if (_appSettings.tabColorMode == ::Agentmaster::TabColorMode::NoColor)
        {
            if (const auto impl = _GetTabImpl(tab))
            {
                impl->SetTabColorSuspended(true);
            }
            return;
        }
        if (!_sessionRegistry)
        {
            return;
        }
        const auto id = _ClaudeSessionForTab(tab);
        if (id.empty())
        {
            return; // not a Claude session tab
        }
        const auto info = _sessionRegistry->Get(id);
        if (!info)
        {
            return;
        }

        std::optional<std::wstring> newHex;
        if (const auto impl = _GetTabImpl(tab))
        {
            if (const auto c = impl->GetRuntimeTabColor())
            {
                newHex = ClaudeColorToHex(*c);
            }
        }
        // Tab color modes — Individual: the pick belongs to THIS session alone. Persist it on the
        // session record (sessions.json via the registry autosave) and fan out to NOTHING; a reset
        // (nullopt) clears the stored color so the next launch deals a fresh one (the per-session
        // analog of SetDirColor's drop-on-reset). The equality guard makes our OWN paints no-ops —
        // _ApplySessionTabColor persists the deal BEFORE painting — so only a genuine user pick lands.
        if (_appSettings.tabColorMode == ::Agentmaster::TabColorMode::Individual)
        {
            const std::wstring stored = info->tabColorHex;
            const std::wstring picked = newHex ? *newHex : std::wstring{};
            if (stored == picked)
            {
                return; // already this session's persisted color (our paint / a settled pick) -> no loop
            }
            // Nav audit: a genuine user pick/reset (the equality guard above filtered our own paints).
            ::Agentmaster::LogNav(L"tab-color " + ::Agentmaster::ShortId(id) + L" -> " + (picked.empty() ? std::wstring{ L"reset" } : picked) + L" (individual)");
            _sessionRegistry->Update(id, [&picked](::Agentmaster::SessionInfo& s) { s.tabColorHex = picked; });
            _ScheduleWindowRecordSave(); // M10: the per-tab color rides in the window record
            return;
        }
        // Dir-keyed modes: color is ONE value per KEY dir — the working dir (default), or the
        // session's inferred dir while it infers (the Inferred mode, or a home-dir launch in any
        // mode — SessionColorKeyDir via SessionInfersWorkingDir) — persisted in
        // dir-colors.json and fanned out to every live tab sharing that key.
        const std::wstring dir = ::Agentmaster::SessionColorKeyDir(_appSettings.tabColorMode, *info);
        if (::Agentmaster::GetDirColor(dir) == newHex)
        {
            return; // already the dir's persisted color (our auto paint / user-pick fan-out / reset) -> no loop
        }
        // Nav audit: a genuine user pick/reset for this color-key dir (the equality guard above
        // filtered our auto paints / fan-out echoes) — it persists + recolors every same-dir tab.
        ::Agentmaster::LogNav(L"tab-color dir=" + dir + L" -> " + (newHex ? *newHex : std::wstring{ L"reset" }));
        ::Agentmaster::SetDirColor(dir, newHex); // upsert the color, or drop it on reset
        _ApplyDirColorToTabs(dir, newHex); // every live tab sharing this color key tracks the change
        _ScheduleWindowRecordSave(); // M10: the per-tab color rides in the window record
    }

    // Agentmaster (launch-model picker -> "Specify..."): show the type-any-model-id prompt over this
    // window. The POPUP is built once and parented into Root() (the tag editor's recipe — a popup
    // child renders in the island's popup root, and a ContentDialog text box would take no
    // keypresses at all); its CHILD is rebuilt per open because it carries this invocation's
    // callback and re-reads the durable model list, which another window may have just extended.
    void TerminalPage::_PromptForModel(std::function<void(winrt::hstring)> onPicked, const std::wstring& seed)
    {
        // Defer past the invoking flyout's close: a MenuFlyout closes asynchronously and restores
        // focus on the way out, which would take it straight back off the prompt's text box.
        Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), onPicked, seed]() {
            const auto page = weak.get();
            if (!page || !page->Root())
            {
                return;
            }
            try
            {
                if (!page->_specifyModelPopup)
                {
                    page->_specifyModelPopup = WUX::Controls::Primitives::Popup{};
                    // Top/left aligned so the host Grid below lands at the window origin.
                    page->_specifyModelPopup.HorizontalAlignment(HorizontalAlignment::Left);
                    page->_specifyModelPopup.VerticalAlignment(VerticalAlignment::Top);
                    WUX::Controls::Grid::SetRow(page->_specifyModelPopup, 0);
                    WUX::Controls::Grid::SetRowSpan(page->_specifyModelPopup, 3); // the whole Root grid (tab row + infobars + content)
                    page->Root().Children().Append(page->_specifyModelPopup);
                }
                // A window-sized dimmed backdrop with the card centered on it — the same modal look
                // the Manager's overlays have. Sized at OPEN time (a popup child gets no layout slot
                // to stretch into), which is also when the window size is known to be current.
                WUX::Controls::Grid host;
                host.Width(std::max(320.0, page->Root().ActualWidth()));
                host.Height(std::max(240.0, page->Root().ActualHeight()));
                host.Background(WUX::Media::SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xA0, 0x00, 0x00, 0x00) });
                // Backdrop press == cancel: close, and deliberately DON'T call onPicked (nothing
                // launches unless a model was committed).
                host.Tapped([weak](const IInspectable&, const WUX::Input::TappedRoutedEventArgs&) {
                    if (const auto p = weak.get())
                    {
                        p->_HideSpecifyModel();
                    }
                });

                auto built = AgentBuildSpecifyModelCard(seed, ::Agentmaster::ParseLaunchModels(page->_appSettings.launchModels), [weak, onPicked](winrt::hstring id) {
                    if (const auto p = weak.get())
                    {
                        p->_HideSpecifyModel();
                    }
                    if (!id.empty())
                    {
                        onPicked(id);
                    }
                });
                host.Children().Append(built.card);
                // Agentmaster (TCM-K2): an open while the prompt is up keeps the keyboard's return target of the
                // first open (the prompt itself is no place to go back to).
                const bool wasOpen = page->_specifyModelPopup.IsOpen();
                page->_specifyModelPopup.Child(host);
                page->_specifyModelPopup.IsOpen(true);
                // Focus the box one tick AFTER the open — on a first open the child has only just
                // been realized and a same-tick Focus on an unlaid-out control no-ops.
                auto box = built.box;
                page->Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak, box, host, wasOpen]() {
                    // Agentmaster (TCM-K2): where the keyboard is right before the box takes it — the terminal, a
                    // Sessions row; a tab header answers "the current tab" (AgentCaptureFocusReturn's rule) —
                    // so _HideSpecifyModel can give it back. Read now, not at the click: the menu's popup has
                    // closed since then and returned the focus to where it was before the menu. Skipped when
                    // the prompt has closed meanwhile (a commit or cancel faster than this tick).
                    if (const auto p = weak.get(); p && !wasOpen && p->_specifyModelPopup && p->_specifyModelPopup.IsOpen())
                    {
                        p->_specifyModelReturnFocus = AgentCaptureFocusReturn(p->Root().XamlRoot(), host, p->_tabView);
                    }
                    if (box)
                    {
                        box.Focus(FocusState::Programmatic);
                    }
                });
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_PromptForModel");
            }
        });
    }

    // The declaration (TerminalPage.h) has the contract. Agentmaster (TCM-K2): the keyboard step. The prompt is a
    // plain Popup, so closing it with the focus in its box only removes the box, and the focus manager moves the
    // focus to whatever it finds next in the window (AgentPanelFocus.h, fact 3): after a Cancel or an Escape from
    // a tab's menu, the keyboard was left somewhere arbitrary. It now goes back to where it was before the prompt
    // opened (_specifyModelReturnFocus), or to the current tab.
    void TerminalPage::_HideSpecifyModel()
    {
        if (_specifyModelPopup)
        {
            // Asked BEFORE the close (the close moves the focus at once) and only for an OPEN prompt: on a closed
            // one, "nothing holds the focus" would read as "the prompt held it". noexcept: a failure answers no.
            const bool heldKeyboard = _specifyModelPopup.IsOpen() && AgentPanelHoldsKeyboard(Root().XamlRoot(), _specifyModelPopup.Child());
            _specifyModelPopup.IsOpen(false);
            _specifyModelPopup.Child(nullptr); // release the card (and its captured callback)
            if (heldKeyboard)
            {
                _ReturnKeyboardAfterPanel(_specifyModelReturnFocus, L"the Specify a model prompt"); // noexcept
            }
        }
        _specifyModelReturnFocus = nullptr; // the next open captures its own target
    }

    // ONE opener for every place this page offers models — the launch dialogs' "Specify…" pill and the "+" card's hover menu —
    // so no surface can wire it differently.
    std::function<void(std::function<void(winrt::hstring)>)> TerminalPage::_ModelSpecifyOpener()
    {
        auto weak = get_weak();
        return [weak](std::function<void(winrt::hstring)> pick) {
            if (const auto page = weak.get())
            {
                page->_PromptForModel(pick);
            }
        };
    }
}
