// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE MISSING-FOLDER GATE (doc/agentmaster/FOLDER_GATE.md): TerminalPage's half.
//
// A session whose working folder was moved, renamed or deleted fails every start: Windows Terminal cannot create the process
// in that folder ("Could not access starting directory", error 0x8007010B), the tab shows only that error, and the liveness
// sweep archives the session a moment later (production, 2026-12-05: "httpasm" after K:\source\KvNode moved). The owner's
// picks (FOLDER_GATE.md §1):
//   * EVERY START MADE BY HAND ASKS FIRST — entering a tab that has not started, Activate, Resume, Restart, Fork, a new session
//     in the folder: [Choose the folder…] [Start anyway] [Cancel], Cancel the default. Cancel starts nothing (an entered tab
//     stays un-started and the tab you were on stays on screen); Start anyway starts as before (and fails).
//   * NOTHING STARTS BY ITSELF IN A MISSING FOLDER, and no dialog opens by itself: a reopened window's focused tab waits (the
//     Agent Manager page shows instead), the restore wake skips it (one log line), Activate All skips it and names it in ONE
//     notice at its end, a Telegram start is refused with the reason in the topic, the automatic restart is refused.
//   * "Choose the folder…" moves ONLY THAT SESSION: its transcript and its folder are moved into the new folder's Claude Code
//     project (copied, verified by SHA-256, swapped in; the originals into <profile>\backups; any failure puts everything back —
//     SessionFolderMove.cpp), the folder's project memory is copied when the new folder has none, the record's folder changes,
//     and a dormant tab gets a new never-started connection for the new folder (_FolderGateRearmDormantTab).
//
// The gate's state is TU-local (every window shares the one UI thread): a TerminalPage data member would change the class
// layout, which needs a purged build (CLAUDE.md, Building FAST #5).

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/utils.hpp" // GuidToPlainString — the session pane's WT_SESSION (the record's tabToken)

#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, LogNav, ShortId, ClaudeProjectsDir, AgentmasterStateDir, the spawn builders
#include "AgentMaster/DialogEcho.h" // ShowFileDialog — the folder picker goes through the one dialog echo (CLI.md §2b)
#include "AgentMaster/Engine.h" // SharedEngine (the claude / codex / pwsh launchers), EnsureClaudeAvailable
#include "AgentMaster/FleetDb.h" // PersistFleetNow — the moved record committed at once (SESSIONS_STORE.md §4.4)
#include "AgentMaster/HooksBridge.h" // PipeName — the rebuilt connection's spec
#include "AgentMaster/Persistence.h" // NormDirKey, DeriveSessionTitle, LoadAppSettings, the folder color / env maps
#include "AgentMaster/ProcessInspect.h" // FindLiveClaudeOnConversation, ConversationHolderText, ResolveWorktreeMainRoot
#include "AgentMaster/SessionFolderMove.h" // the probe, the plan, the move (the gate's engine half)
#include "AgentMaster/SessionRegistry.h" // GetWithoutQueue / Get / Update / RetireHostToken / SetInjector
#include "AgentMaster/TranscriptStore.h" // FindGitRootForDir — the new folder's canonical root for its project memory

#include <shobjidl.h> // IFileOpenDialog — "Choose the folder…"

#include <unordered_map>
#include <unordered_set>

using namespace winrt;
using namespace winrt::Microsoft::Terminal;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Windows::UI::Core; // CoreDispatcherPriority
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Media;

namespace
{
    /// <summary>
    /// How long a "Start anyway" stays good for its session (or folder): long enough for the start's own chain — a resume that
    /// opens a dormant tab and then starts it in place passes two gates — and short enough that the next start, minutes later,
    /// asks again.
    /// </summary>
    constexpr uint64_t kFolderGateApprovalMs = 60'000;

    /// <summary>Approved keys (a session id, or "folder:" + NormDirKey for a new session) -> GetTickCount64 at which the
    /// approval ends. UI thread only (every window shares it).</summary>
    std::unordered_map<std::wstring, uint64_t> g_folderGateApprovals;

    /// <summary>Keys whose dialog is up or queued: a second start of the same session asks nothing more meanwhile.</summary>
    std::unordered_set<std::wstring> g_folderGateAsking;

    /// <summary>Sessions whose move runs on a worker now: every start of theirs is held until it answers.</summary>
    std::unordered_set<std::wstring> g_folderGateMoving;

    /// <summary>Per window (its id): the "title — folder" lines Activate All skipped, shown in ONE notice when its drip ends.</summary>
    std::unordered_map<std::wstring, std::vector<std::wstring>> g_folderGateBulkSkips;

    /// <summary>The approval key of a gate: the session id, or the folder's normalized key for a start no session owns yet.</summary>
    /// <param name="sessionId">The session ("" for a new session).</param>
    /// <param name="folder">The folder.</param>
    /// <returns>The key.</returns>
    /// <exception cref="std::bad_alloc">If the key cannot be allocated.</exception>
    std::wstring FolderGateKey(const std::wstring& sessionId, const std::wstring& folder)
    {
        return !sessionId.empty() ? sessionId : (L"folder:" + ::Agentmaster::NormDirKey(folder));
    }

    /// <summary>A byte count in words for the confirmation ("516 MB", "12 KB").</summary>
    /// <param name="bytes">The size.</param>
    /// <returns>The words.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring FolderGateSizeText(uint64_t bytes)
    {
        if (bytes >= 1024ull * 1024ull * 1024ull)
        {
            // One decimal ("1.5 GB"): to_wstring of a double prints six, so the tenths are formatted here.
            const uint64_t tenths = bytes * 10 / (1024ull * 1024ull * 1024ull);
            return std::to_wstring(tenths / 10) + L"." + std::to_wstring(tenths % 10) + L" GB";
        }
        if (bytes >= 1024ull * 1024ull)
        {
            return std::to_wstring(bytes / (1024ull * 1024ull)) + L" MB";
        }
        if (bytes >= 1024ull)
        {
            return std::to_wstring(bytes / 1024ull) + L" KB";
        }
        return std::to_wstring(bytes) + L" bytes";
    }

    /// <summary>
    /// The folder picker of "Choose the folder…": IFileOpenDialog in folder mode, opened where the missing folder used to be (its
    /// nearest existing parent), through DialogEcho like every dialog Agentmaster opens.
    /// </summary>
    /// <param name="owner">The window that owns the modal picker.</param>
    /// <param name="startIn">Where it opens ("" = the shell's last place).</param>
    /// <returns>The picked folder; nullopt when the user cancelled or the picker failed.</returns>
    /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
    std::optional<std::wstring> PickFolderNewPlace(HWND owner, const std::wstring& startIn)
    {
        winrt::com_ptr<IFileOpenDialog> dialog;
        if (FAILED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dialog.put()))))
        {
            return std::nullopt;
        }
        dialog->SetTitle(L"Choose the folder's new place");
        dialog->SetOkButtonLabel(L"Choose this folder");
        FILEOPENDIALOGOPTIONS options{};
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        if (!startIn.empty())
        {
            winrt::com_ptr<IShellItem> start;
            if (SUCCEEDED(::SHCreateItemFromParsingName(startIn.c_str(), nullptr, IID_PPV_ARGS(start.put()))) && start)
            {
                dialog->SetFolder(start.get());
            }
        }
        if (FAILED(::Agentmaster::DialogEcho::ShowFileDialog(dialog.get(), owner, L"Choose the folder's new place", L"folder")))
        {
            return std::nullopt; // cancelled
        }
        winrt::com_ptr<IShellItem> item;
        if (FAILED(dialog->GetResult(item.put())))
        {
            return std::nullopt;
        }
        PWSTR path = nullptr;
        if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path)
        {
            return std::nullopt;
        }
        std::wstring picked{ path };
        ::CoTaskMemFree(path);
        return picked;
    }

    /// <summary>A wrapping text line for a dialog body.</summary>
    /// <param name="text">The text.</param>
    /// <param name="selectable">True for a path the user may copy.</param>
    /// <returns>The TextBlock.</returns>
    TextBlock FolderGateLine(const std::wstring& text, bool selectable = false)
    {
        TextBlock line{};
        line.Text(winrt::hstring{ text });
        line.TextWrapping(TextWrapping::Wrap);
        line.IsTextSelectionEnabled(selectable);
        return line;
    }

    /// <summary>A "label: value" line for a dialog body, the label dimmed (the tab trail's reopen dialog's look).</summary>
    /// <param name="label">The label.</param>
    /// <param name="value">The value.</param>
    /// <returns>The TextBlock.</returns>
    TextBlock FolderGateFact(const std::wstring& label, const std::wstring& value)
    {
        TextBlock line{};
        line.TextWrapping(TextWrapping::Wrap);
        line.IsTextSelectionEnabled(true);
        winrt::Windows::UI::Xaml::Documents::Run name{};
        name.Text(winrt::hstring{ label + L":  " });
        name.Foreground(SolidColorBrush{ winrt::Windows::UI::ColorHelper::FromArgb(0xFF, 0x9A, 0x9A, 0x9A) });
        winrt::Windows::UI::Xaml::Documents::Run text{};
        text.Text(winrt::hstring{ value });
        line.Inlines().Append(name);
        line.Inlines().Append(text);
        return line;
    }
}

namespace winrt::TerminalApp::implementation
{
    bool TerminalPage::_FolderGatePasses(const std::wstring& sessionId, const std::wstring& folder, const std::wstring& what, std::function<void(std::wstring)> proceed)
    {
        try
        {
            // POWERSHELL7.md: without PowerShell 7 no session starts at all, whatever its folder. Asked first, and never overridden:
            // the held start runs this gate again once it is there, with the folder still to be judged.
            if (!_PowerShellGatePasses(what, [proceed]() { proceed(std::wstring{}); }))
            {
                return false;
            }
            if (folder.empty())
            {
                return true; // no folder recorded: nothing to judge (the start behaves as it always did)
            }
            const std::wstring key = FolderGateKey(sessionId, folder);
            const std::wstring sid8 = sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId);
            if (!sessionId.empty() && g_folderGateMoving.count(sessionId) != 0)
            {
                // Its files are being moved this moment: a start now would run against half-made copies (or the old folder).
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" " + what + L" held: its move to a new folder runs now\n");
                return false;
            }
            const uint64_t now = ::GetTickCount64();
            if (const auto it = g_folderGateApprovals.find(key); it != g_folderGateApprovals.end())
            {
                if (now < it->second)
                {
                    return true; // "Start anyway" said so a moment ago (its chain may pass several gates)
                }
                g_folderGateApprovals.erase(it);
            }
            const auto probe = ::Agentmaster::ProbeWorkingFolder(folder);
            if (probe.state == ::Agentmaster::WorkingFolderState::Present)
            {
                return true;
            }
            const std::wstring problem = ::Agentmaster::WorkingFolderProblemText(probe);
            // A start nobody at the PC asked for never opens a dialog there: the phone gets the reason, an automatic restart
            // records it (its series goes on, each try refused, until the folder is back).
            if (_remoteLaunchInFlight)
            {
                _NoteRemoteLaunchRefusal(::Agentmaster::RemoteLaunchResult::Failed,
                                         L"The session's folder " + folder + L" " + problem + L". Open the session at the PC to point it at the folder's new place.");
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" " + what + L" from Telegram refused: " + folder + L" " + problem + L"\n");
                return false;
            }
            if (_connectionLostRestartInFlight)
            {
                _connectionLostRestartRefusal = L"its folder " + folder + L" " + problem;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" automatic restart refused: " + folder + L" " + problem + L"\n");
                return false;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" " + what + L" held: " + folder + L" " + problem + L" - asking\n");
            if (g_folderGateAsking.count(key) != 0)
            {
                return false; // its dialog is up already: this start waits on the same answer
            }
            // Asked on the next tick, never from inside the start's own call: the seams run in event handlers (a selection
            // change, a menu's click), where a dialog's modal wait must not begin. The asking mark goes in only once the ask is
            // queued (the callback runs later on this same UI thread, so it always finds the mark): a RunAsync that throws must
            // not leave a mark nothing would ever clear, which would hold every later start of the session silently.
            Dispatcher().RunAsync(CoreDispatcherPriority::Normal, [weak = get_weak(), sessionId, folder, what, proceed = std::move(proceed), key]() {
                if (const auto self = weak.get())
                {
                    self->_FolderGateAsk(sessionId, folder, what, proceed);
                }
                else
                {
                    g_folderGateAsking.erase(key); // the window closed in between: nothing will ask
                }
            });
            g_folderGateAsking.insert(key);
            return false;
        }
        catch (...)
        {
            // Rule #18. Recovery: an unjudged start goes on as it always did (the gate never blocks what it cannot judge).
            ::Agentmaster::AgentLogCaughtException(L"_FolderGatePasses");
            return true;
        }
    }

    winrt::fire_and_forget TerminalPage::_FolderGateAsk(std::wstring sessionId, std::wstring folder, std::wstring what, std::function<void(std::wstring)> proceed)
    {
        const std::wstring key = FolderGateKey(sessionId, folder);
        const auto weak = get_weak();
        // Terminate-net: an exception escaping a fire_and_forget is std::terminate (every window). The asking mark is cleared on
        // every way out, or this session could never ask again.
        try
        {
            const auto presenter{ _dialogPresenter.get() };
            if (!presenter)
            {
                g_folderGateAsking.erase(key);
                co_return; // a window still starting has nowhere to show it: the start simply did not happen
            }
            const auto info = (_sessionRegistry && !sessionId.empty()) ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
            const std::wstring title = info && !info->title.empty() ? info->title : ::Agentmaster::DeriveSessionTitle(folder);
            const auto probe = ::Agentmaster::ProbeWorkingFolder(folder);
            if (probe.state == ::Agentmaster::WorkingFolderState::Present)
            {
                // The folder came back between the start and this tick: start as if nothing happened.
                g_folderGateAsking.erase(key);
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + (sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId)) + L" " + folder + L" is back: " + what + L" goes on\n");
                proceed(std::wstring{});
                co_return;
            }

            StackPanel body{};
            body.Spacing(8);
            body.MaxWidth(520);
            body.Children().Append(FolderGateLine(folder, true));
            body.Children().Append(FolderGateLine(L"It " + ::Agentmaster::WorkingFolderProblemText(probe) + L"."));
            body.Children().Append(FolderGateLine(L"A start there fails (\u201CCould not access starting directory\u201D). Put the folder back, choose its new place, or start anyway."));
            if (!sessionId.empty())
            {
                body.Children().Append(FolderGateLine(L"Choose the folder\u2026 moves only this session: its conversation goes into the new folder's Claude Code project "
                                                      L"(copied, checked, then swapped in; the originals are kept in Agentmaster's backups), and the folder's project memory "
                                                      L"is copied when the new folder has none."));
            }
            else
            {
                body.Children().Append(FolderGateLine(L"Choose the folder\u2026 opens the new session in the folder you pick."));
            }
            ContentDialog dialog;
            dialog.Tag(winrt::box_value(L"agentmaster-dark")); // Agentmaster: force dark (Agent Manager UI) — see TerminalWindow::ShowDialog
            dialog.Title(winrt::box_value(winrt::hstring{ sessionId.empty() ? std::wstring{ L"This folder is missing" } : (L"The folder of \u201C" + title + L"\u201D is missing") }));
            dialog.Content(body);
            dialog.PrimaryButtonText(L"Choose the folder\u2026");
            dialog.SecondaryButtonText(L"Start anyway");
            dialog.CloseButtonText(L"Cancel");
            dialog.DefaultButton(ContentDialogButton::Close); // the owner's pick: Enter and Esc both cancel
            ::Agentmaster::LogNav(L"folder-gate ask " + (sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId)) + L" " + what + L" folder=" + folder);
            const auto result = co_await presenter.ShowDialog(dialog);
            g_folderGateAsking.erase(key);
            const auto self = weak.get(); // ShowDialog awaited: the window may be gone
            if (!self)
            {
                co_return;
            }
            if (result == ContentDialogResult::Primary)
            {
                ::Agentmaster::LogNav(L"folder-gate choose " + (sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId)));
                self->_FolderGateChooseFolder(sessionId, folder, what, proceed);
            }
            else if (result == ContentDialogResult::Secondary)
            {
                // Start anyway: today's behavior, on purpose (the start fails while the folder is gone).
                g_folderGateApprovals[key] = ::GetTickCount64() + kFolderGateApprovalMs;
                ::Agentmaster::LogNav(L"folder-gate start-anyway " + (sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId)) + L" " + what);
                proceed(std::wstring{});
            }
            else
            {
                // Cancel (or a dialog the presenter could not show: another one was up): nothing starts, nothing changes.
                ::Agentmaster::LogNav(L"folder-gate cancel " + (sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId)) + L" " + what);
            }
        }
        catch (...)
        {
            g_folderGateAsking.erase(key);
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateAsk");
        }
    }

    winrt::fire_and_forget TerminalPage::_FolderGateChooseFolder(std::wstring sessionId, std::wstring folder, std::wstring what, std::function<void(std::wstring)> proceed)
    {
        const auto weak = get_weak();
        const auto dispatcher{ Dispatcher() };
        const std::wstring sid8 = sessionId.empty() ? std::wstring{ L"(new)" } : ::Agentmaster::ShortId(sessionId);
        bool marked = false; // this run put the session in g_folderGateMoving (cleared on every way out)
        try
        {
            const HWND owner = _hostingHwnd.value_or(::GetActiveWindow());
            const auto picked = PickFolderNewPlace(owner, ::Agentmaster::NearestExistingFolder(folder));
            if (!picked)
            {
                ::Agentmaster::LogNav(L"folder-gate choose-cancel " + sid8);
                co_return;
            }
            const std::wstring newFolder = *picked;
            if (sessionId.empty())
            {
                // A new session: nothing of it exists yet, so there is nothing to move — it opens in the folder picked.
                ::Agentmaster::LogNav(L"folder-gate new-session-in " + newFolder);
                proceed(newFolder);
                co_return;
            }
            // A claude running this conversation (another window, another Agentmaster, a terminal) appends to its transcript:
            // moving the file under it would lose what it writes next, so the move is refused (OBSERVER.md §22's lookup).
            if (const auto holder = ::Agentmaster::FindLiveClaudeOnConversation(sessionId))
            {
                co_await _FolderGateTell(L"The session was not moved",
                                         ::Agentmaster::ConversationHolderText(*holder, ::Agentmaster::LocalClockText(holder->startUnixMs)) +
                                             L" runs this conversation now. Close that claude first (or Deactivate its tab), then choose the folder again. Nothing was changed.");
                co_return;
            }
            const auto info = _sessionRegistry ? _sessionRegistry->GetWithoutQueue(sessionId) : std::nullopt;
            const bool codex = info && info->kind == ::Agentmaster::AgentKind::Codex;
            const std::wstring title = info && !info->title.empty() ? info->title : ::Agentmaster::DeriveSessionTitle(folder);

            ::Agentmaster::SessionFolderMoveRequest request;
            request.sessionId = sessionId;
            request.oldFolder = folder;
            request.newFolder = newFolder;
            request.projectsDir = ::Agentmaster::ClaudeProjectsDir();
            request.backupRoot = ::Agentmaster::AgentmasterStateDir() + L"\\backups";
            request.moveTranscript = !codex; // a Codex rollout is filed by date, not by folder: only the record changes
            if (!codex)
            {
                // The old folder is gone, so its git root cannot be read: its memory is looked for under its own name (a session
                // started at a repository's root, the common case). The new folder's memory is keyed as Claude Code keys it.
                request.memoryFrom = ::Agentmaster::ClaudeMemoryFolderFor(request.projectsDir, folder, {});
                request.memoryTo = ::Agentmaster::ClaudeMemoryFolderFor(request.projectsDir, newFolder, [](const std::wstring& dir) {
                    const std::wstring main = ::Agentmaster::ResolveWorktreeMainRoot(dir);
                    return !main.empty() ? main : ::Agentmaster::FindGitRootForDir(dir);
                });
            }
            request.recordText = L"id: " + sessionId + L"\r\ntitle: " + title + L"\r\nkind: " + (codex ? L"Codex" : L"Claude Code") + L"\r\nworking folder: " + folder +
                                 L"\r\ninferred folder: " + (info ? info->inferredWorkingDir : std::wstring{}) + L"\r\n";

            // The plan reads the files (a sidecar can hold thousands): off the UI thread.
            co_await winrt::resume_background();
            const auto plan = ::Agentmaster::PlanSessionFolderMove(request);
            co_await wil::resume_foreground(dispatcher);
            auto self = weak.get();
            if (!self)
            {
                co_return;
            }
            if (!plan.ok)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" move to " + newFolder + L" refused: " + plan.refusal + L"\n");
                co_await self->_FolderGateTell(L"The session was not moved", L"It can't be moved to " + newFolder + L": " + plan.refusal + L". Nothing was changed.");
                co_return;
            }

            // The confirmation: exactly what will happen, before anything does.
            const auto presenter{ self->_dialogPresenter.get() };
            if (!presenter)
            {
                co_return;
            }
            StackPanel body{};
            body.Spacing(6);
            body.MaxWidth(560);
            body.Children().Append(FolderGateFact(L"From", folder));
            body.Children().Append(FolderGateFact(L"To", newFolder));
            std::wstring conversation;
            if (codex)
            {
                conversation = L"Codex keeps its own rollouts: nothing to move";
            }
            else if (plan.transcript.empty())
            {
                conversation = L"none yet: nothing to move";
            }
            else if (!plan.transcriptMoves)
            {
                conversation = L"filed under the new folder's project already: nothing to move";
            }
            else
            {
                conversation = FolderGateSizeText(plan.transcriptBytes) + (plan.sidecarFiles > 0 ? (L" + its folder of " + std::to_wstring(plan.sidecarFiles) + L" file(s), " + FolderGateSizeText(plan.sidecarBytes)) : std::wstring{}) +
                               L", moved to " + plan.targetProject + L": copied, checked by SHA-256, swapped in; the originals go into " + request.backupRoot;
            }
            body.Children().Append(FolderGateFact(L"Conversation", conversation));
            if (!codex)
            {
                body.Children().Append(FolderGateFact(L"Project memory", plan.memoryNote));
            }
            body.Children().Append(FolderGateLine(L"Only this session moves: other sessions of " + folder + L" ask again when they start. Its tab color and per-folder "
                                                  L"environment come along when the new folder has none. Any failure puts everything back."));
            ContentDialog confirm;
            confirm.Tag(winrt::box_value(L"agentmaster-dark"));
            confirm.Title(winrt::box_value(winrt::hstring{ L"Move \u201C" + title + L"\u201D to its new folder?" }));
            confirm.Content(body);
            confirm.PrimaryButtonText(L"Move and start");
            confirm.CloseButtonText(L"Cancel");
            confirm.DefaultButton(ContentDialogButton::Primary);
            const auto answer = co_await presenter.ShowDialog(confirm);
            self = weak.get();
            if (!self)
            {
                co_return;
            }
            if (answer != ContentDialogResult::Primary)
            {
                ::Agentmaster::LogNav(L"folder-gate move-cancel " + sid8);
                co_return;
            }

            // THE MOVE, on a worker (a transcript can be hundreds of MB). Every start of the session is held meanwhile.
            g_folderGateMoving.insert(sessionId);
            marked = true;
            ::Agentmaster::LogNav(L"folder-gate move-begin " + sid8 + L" " + folder + L" -> " + newFolder);
            co_await winrt::resume_background();
            const auto moved = ::Agentmaster::MoveSessionFolder(request, plan);
            co_await wil::resume_foreground(dispatcher);
            g_folderGateMoving.erase(sessionId);
            marked = false;
            std::wstring steps;
            for (const auto& step : moved.steps)
            {
                steps += L"\n    " + step;
            }
            for (const auto& left : moved.leftovers)
            {
                steps += L"\n    left over (its copy is in the backup): " + left;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" move " + folder + L" -> " + newFolder + (moved.ok ? L" DONE" : (L" FAILED: " + moved.error)) +
                                                            (moved.backupFolder.empty() ? std::wstring{} : (L" (backup " + moved.backupFolder + L")")) + steps + L"\n");
            self = weak.get();
            if (!self)
            {
                co_return; // the files are where the move left them; the record keeps the old folder until a window applies it
            }
            if (!moved.ok)
            {
                ::Agentmaster::LogNav(L"folder-gate move-done " + sid8 + L" (failed)");
                co_await self->_FolderGateTell(L"The session was not moved",
                                               L"The move failed: " + moved.error + L"." +
                                                   (moved.rollbackIncomplete ? std::wstring{ L"" } : std::wstring{ L" Everything was put back: the session's files are as they were." }));
                co_return;
            }
            self->_FolderGateApplyMove(sessionId, folder, newFolder);
            ::Agentmaster::LogNav(L"folder-gate move-done " + sid8 + L" -> " + newFolder);
            proceed(newFolder);
        }
        catch (...)
        {
            if (marked)
            {
                g_folderGateMoving.erase(sessionId); // never leave the session held forever
            }
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateChooseFolder");
        }
    }

    winrt::Windows::Foundation::IAsyncAction TerminalPage::_FolderGateTell(std::wstring title, std::wstring text)
    {
        // An awaited IAsyncAction (never a fire_and_forget): the callers' own try blocks receive what it throws.
        const auto presenter{ _dialogPresenter.get() };
        if (!presenter)
        {
            co_return;
        }
        StackPanel body{};
        body.MaxWidth(520);
        body.Children().Append(FolderGateLine(text, true));
        ContentDialog dialog;
        dialog.Tag(winrt::box_value(L"agentmaster-dark"));
        dialog.Title(winrt::box_value(winrt::hstring{ title }));
        dialog.Content(body);
        dialog.CloseButtonText(L"OK");
        dialog.DefaultButton(ContentDialogButton::Close);
        co_await presenter.ShowDialog(dialog);
    }

    void TerminalPage::_FolderGateApplyMove(const std::wstring& sessionId, const std::wstring& oldFolder, const std::wstring& newFolder)
    {
        try
        {
            // The record: its folder, and its inferred folder when that lay under the old one. Committed at once: a crash right
            // after the move must not leave a record that still names the old folder over files that left it.
            if (_sessionRegistry && _sessionRegistry->GetWithoutQueue(sessionId))
            {
                _sessionRegistry->Update(sessionId, [&](::Agentmaster::SessionInfo& s) {
                    s.workingDir = newFolder;
                    if (!s.inferredWorkingDir.empty())
                    {
                        s.inferredWorkingDir = ::Agentmaster::RerootPathUnderFolder(s.inferredWorkingDir, oldFolder, newFolder);
                    }
                });
                ::Agentmaster::PersistFleetNow();
            }
            // The folder's own settings come along only into a folder that has none (never overwritten).
            if (const auto color = ::Agentmaster::GetDirColor(oldFolder); color && !::Agentmaster::GetDirColor(newFolder))
            {
                ::Agentmaster::SetDirColor(newFolder, color);
            }
            if (const auto env = ::Agentmaster::GetDirEnv(oldFolder); !env.empty() && ::Agentmaster::GetDirEnv(newFolder).empty())
            {
                ::Agentmaster::SetDirEnv(newFolder, env);
            }
            // A dormant tab here still holds a connection built for the old folder: rebuild it for the new one, and repaint it.
            if (const auto it = _claudeTabs.find(sessionId); it != _claudeTabs.end())
            {
                if (const auto tab = it->second.get())
                {
                    _FolderGateRearmDormantTab(sessionId);
                    _ApplySessionTabColor(tab, sessionId, newFolder);
                }
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + ::Agentmaster::ShortId(sessionId) + L" now works in " + newFolder + L" (was " + oldFolder + L")\n");
        }
        catch (...)
        {
            // Rule #18. Recovery: the files moved; a record left on the old folder asks again at its next start (and "Choose the
            // folder" then finds the conversation filed under the new project already: only the record changes).
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateApplyMove");
        }
    }

    bool TerminalPage::_FolderGateRearmDormantTab(const std::wstring& sessionId)
    {
        try
        {
            if (!_sessionRegistry || !_hooksBridge)
            {
                return false;
            }
            const auto it = _claudeTabs.find(sessionId);
            const auto tab = it != _claudeTabs.end() ? it->second.get() : nullptr;
            if (!tab)
            {
                return false; // not hosted here: nothing to rebuild
            }
            const auto info = _sessionRegistry->Get(sessionId);
            if (!info || !info->live || info->external)
            {
                return false; // closed, or an adopted session whose ConPTY is the user's own shell (never ours to swap)
            }
            const auto tabImpl = _GetTabImpl(tab);
            const auto rootPane = tabImpl ? tabImpl->GetRootPane() : nullptr;
            if (!rootPane)
            {
                return false;
            }
            // The session's OWN pane: the leaf whose WT_SESSION is the record's tabToken (a split's sibling shell is never it),
            // else the tab's first terminal pane — _ResolveDeactivateTarget's walk.
            std::shared_ptr<Pane> sessionPane;
            TermControl control{ nullptr };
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
                                    sessionPane = p;
                                    return true;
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
                sessionPane = firstPane;
            }
            if (!control || !sessionPane || control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
            {
                return false; // only a tab that has not started holds a connection to rebuild (a started one restarts by itself)
            }
            const auto sid8 = ::Agentmaster::ShortId(sessionId);
            const std::wstring dir = info->workingDir; // the NEW folder (the record changed first)
            const std::wstring title = info->title;
            const bool isCodex = info->kind == ::Agentmaster::AgentKind::Codex;
            std::wstring mode;
            TerminalConnection::ConptyConnection newConn{ nullptr };
            if (isCodex)
            {
                // Resume the rollout when it still exists, else fresh (rollout-gated, Rule #6) — the park's own Codex recipe.
                std::wstring resumeUuid;
                if (!info->codexSessionId.empty() && !::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), info->codexSessionId).empty())
                {
                    resumeUuid = info->codexSessionId;
                }
                mode = resumeUuid.empty() ? L"fresh" : L"resume";
                const std::wstring commandline = ::Agentmaster::BuildCodexCommandline(resumeUuid, {}, ::Agentmaster::SharedEngine().codexExePath);
                const auto codexEnv = ::Agentmaster::ResolveSessionEnv(::Agentmaster::LoadAppSettings(), dir);
                const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, commandline);
                newConn = _BuildAgentConnection(hostedCmd, dir, title, codexEnv, /*inheritCursor*/ false);
            }
            else
            {
                if (!::Agentmaster::EnsureClaudeAvailable())
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" tab not rebuilt - no native claude.exe (its start will say so)\n");
                    return false;
                }
                const auto appSettings = ::Agentmaster::LoadAppSettings();
                std::optional<::Agentmaster::LaunchArgs> launchArgs;
                std::optional<::Agentmaster::CompiledClaudeLaunch> compiledLaunch;
                std::wstring launchError;
                if (!_ResolveLaunchForSpawn({}, sessionId, dir, appSettings, launchArgs, compiledLaunch, launchError))
                {
                    ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" tab not rebuilt - its preset can't launch: " + launchError + L"\n");
                    return false;
                }
                // Workspace trust for the NEW folder now, at this launch seam (the start may be hours away; the flag is durable).
                ::Agentmaster::PrepareManagedClaudeWorkspace(dir, appSettings);
                const auto spec = ::Agentmaster::BuildClaudeRestartSpec(dir, title, _hooksBridge->PipeName(), sessionId, appSettings, ::Agentmaster::SharedEngine().claudeExePath,
                                                                        info->forkParentId, compiledLaunch ? &*compiledLaunch : nullptr);
                const auto holdGate = ::Agentmaster::ConversationHoldGateForSpec(spec); // OBSERVER.md §22: the start still checks for a holder
                const std::wstring hostedCmd = ::Agentmaster::BuildPwshHostedCommandline(::Agentmaster::SharedEngine().pwshExePath, spec.commandline, spec.authTokenEnv, holdGate ? &*holdGate : nullptr);
                newConn = _BuildAgentConnection(hostedCmd, dir, title, spec.env, /*inheritCursor*/ false);
                mode = !spec.attachJobId.empty()                                       ? (L"attach to background job " + spec.attachJobId) :
                       spec.commandline.find(L"--fork-session") != std::wstring::npos ? std::wstring{ L"re-fork" } :
                       spec.commandline.find(L"--resume ") != std::wstring::npos      ? std::wstring{ L"resume" } :
                                                                                         std::wstring{ L"fresh (same id)" };
            }
            if (!newConn)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" tab not rebuilt - connection build failed\n");
                return false;
            }
            // The donor: the restored tab's own recipe (_MakePane around a never-started connection; never laid out, so its control
            // stays uninitialized). Only its content is kept.
            std::shared_ptr<Pane> donor;
            TerminalApp::TerminalPaneContent donorContent{ nullptr };
            TermControl newControl{ nullptr };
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
            if (!donor || !donorContent || !newControl)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" tab not rebuilt - the pane could not be built\n");
                return false;
            }
            // The managed content's flags, as the launch path sets them: no auto-close on exit, the managed broadcast exclusion.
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
            std::wstring oldWt;
            if (const auto oldConn = control.Connection())
            {
                oldWt = ::Microsoft::Console::Utils::GuidToPlainString(oldConn.SessionId());
            }
            const std::wstring newWt = ::Microsoft::Console::Utils::GuidToPlainString(newConn.SessionId());
            // THE SWAP: the never-started old content closes (no process ran in it), the new one takes its place in the same pane.
            if (!tabImpl->ReplacePaneContent(sessionPane, donor))
            {
                _LaneMarkAllDirty();
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" tab not rebuilt - the tab refused the content swap\n");
                return false;
            }
            _LaneMarkAllDirty(); // UI_THREAD.md §20e: the pane's control changed — the lanes' tab table walks it again
            if (!oldWt.empty())
            {
                _sessionRegistry->RetireHostToken(sessionId, oldWt); // the closed connection never hosts this session again
            }
            // Only the host identity changes: the record stays exactly as the restore made it (dormant, its state, its queue).
            _sessionRegistry->Update(sessionId, [&](::Agentmaster::SessionInfo& s) { s.tabToken = newWt; });
            if (!isCodex)
            {
                const auto conn = newConn;
                _sessionRegistry->SetInjector(sessionId, [conn](const std::wstring& text) {
                    const auto* begin = reinterpret_cast<const char16_t*>(text.data());
                    conn.WriteInput(winrt::array_view<const char16_t>{ begin, begin + text.size() });
                });
            }
            _AttachClaudeOverlay(tab, sessionId); // the badge lived in the closed content's slot
            _TrackSessionStartedOn(sessionId, newControl); // started flips when THIS control initializes (entering the tab)
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + sid8 + L" dormant tab rebuilt for " + dir + L" (a never-started " + mode + L" connection wt=" + newWt +
                                                            L", replacing wt=" + oldWt + L")\n");
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the tab keeps its old connection; entering it asks again (its folder is still the old one there).
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateRearmDormantTab");
            return false;
        }
    }

    bool TerminalPage::_FolderGateHoldsTabSelection(const winrt::TerminalApp::Tab& tab, const winrt::Windows::Foundation::IInspectable& previousItem)
    {
        try
        {
            if (!tab || !_sessionRegistry)
            {
                return false;
            }
            const auto sessionId = _ClaudeSessionForTab(tab);
            if (sessionId.empty())
            {
                return false; // a shell or Settings tab: nothing of ours starts
            }
            const auto control = _ControlForSession(sessionId);
            if (!control || control.ConnectionState() != TerminalConnection::ConnectionState::NotConnected)
            {
                return false; // running (or ended): entering it starts nothing
            }
            const auto info = _sessionRegistry->GetWithoutQueue(sessionId);
            if (!info)
            {
                return false;
            }
            const bool passes = _FolderGatePasses(sessionId, info->workingDir, L"entering its tab", [weak = get_weak(), sessionId](std::wstring) {
                // Start anyway / the folder moved: enter the tab again — the gate passes now, and its first layout starts it.
                if (const auto self = weak.get())
                {
                    if (const auto it = self->_claudeTabs.find(sessionId); it != self->_claudeTabs.end())
                    {
                        if (const auto again = it->second.get())
                        {
                            if (const auto item = again.TabViewItem())
                            {
                                self->_tabView.SelectedItem(item);
                            }
                        }
                    }
                }
            });
            if (passes)
            {
                return false;
            }
            // Held: the tab you were on stays on screen — the selection goes back before the content would swap (the
            // Shift+Click veto's own revert), and the un-started tab is never laid out, so it never starts.
            if (_managerPageVisible)
            {
                _DeselectTabStripForManagerPage();
            }
            else if (previousItem)
            {
                _revertingTabSelection = true;
                auto clearReverting = wil::scope_exit([this]() noexcept { _revertingTabSelection = false; });
                _tabView.SelectedItem(previousItem);
            }
            else
            {
                _ShowManagerPage(L"the tab entered has a missing folder");
            }
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the switch goes on as it always did (the gate never blocks what it cannot judge).
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateHoldsTabSelection");
            return false;
        }
    }

    bool TerminalPage::_FolderGateSkipsAutomaticStart(const std::wstring& sessionId, std::wstring_view starter, bool collectForNotice)
    {
        try
        {
            if (!_sessionRegistry)
            {
                return false;
            }
            const auto info = _sessionRegistry->GetWithoutQueue(sessionId);
            if (!info || info->workingDir.empty())
            {
                return false;
            }
            const auto probe = ::Agentmaster::ProbeWorkingFolder(info->workingDir);
            if (probe.state == ::Agentmaster::WorkingFolderState::Present)
            {
                return false;
            }
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[folder-gate] " + ::Agentmaster::ShortId(sessionId) + L" not started by " + std::wstring{ starter } + L": " + info->workingDir + L" " +
                                                            ::Agentmaster::WorkingFolderProblemText(probe) + L" (its tab stays dormant; entering it asks)\n");
            if (collectForNotice)
            {
                g_folderGateBulkSkips[_windowId].push_back(L"\u201C" + (info->title.empty() ? ::Agentmaster::ShortId(sessionId) : info->title) + L"\u201D \x2014 " + info->workingDir);
            }
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: the automatic start goes on as it always did.
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateSkipsAutomaticStart");
            return false;
        }
    }

    void TerminalPage::_FolderGateFinishBulkSkips()
    {
        try
        {
            const auto it = g_folderGateBulkSkips.find(_windowId);
            if (it == g_folderGateBulkSkips.end())
            {
                return;
            }
            std::vector<std::wstring> lines = std::move(it->second);
            g_folderGateBulkSkips.erase(it);
            if (lines.empty())
            {
                return;
            }
            std::wstring text = std::to_wstring(lines.size()) + (lines.size() == 1 ? L" tab was" : L" tabs were") +
                                L" not started because the folder is missing (moved, renamed or deleted):\n";
            for (const auto& line : lines)
            {
                text += L"\n" + line;
            }
            text += L"\n\nThey stay dormant. Enter one to point it at its folder's new place, or start it anyway.";
            // One notice for the whole drip, shown when it ends (fire and forget: the drip does not wait on the user).
            [](winrt::weak_ref<TerminalPage> weak, std::wstring body) -> winrt::fire_and_forget {
                try
                {
                    if (const auto self = weak.get())
                    {
                        co_await self->_FolderGateTell(L"Some tabs were not started", body);
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"_FolderGateFinishBulkSkips (notice)");
                }
            }(get_weak(), std::move(text));
        }
        catch (...)
        {
            // Rule #18. Recovery: no notice; each skip has its own [folder-gate] line in hooks.log.
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateFinishBulkSkips");
        }
    }

    bool TerminalPage::_FolderGateRestoreFocusWaits(const winrt::TerminalApp::Tab& tab)
    {
        try
        {
            if (!tab)
            {
                return false;
            }
            const auto sessionId = _ClaudeSessionForTab(tab);
            if (sessionId.empty())
            {
                return false; // a shell: it never waits on a folder of ours
            }
            return _FolderGateSkipsAutomaticStart(sessionId, L"the window's reopen (its focused tab; the Agent Manager page shows instead)", false);
        }
        catch (...)
        {
            // Rule #18. Recovery: the reopen selects its focused tab as it always did.
            ::Agentmaster::AgentLogCaughtException(L"_FolderGateRestoreFocusWaits");
            return false;
        }
    }
}
