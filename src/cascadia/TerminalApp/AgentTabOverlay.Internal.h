// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster per-tab link badge / overlay (4 partial files)
// The top-right terminal HUD on every classified tab + its pencil-toggled summary panel
// (TAB_OVERLAY.md). ONE class (AgentTabOverlay) split from the former 3221-line .cpp; all four
// share AgentTabOverlay.Internal.h.
//
// Partial files in this group (★ marks THIS file):
//   AgentTabOverlay.cpp          - CORE: ctor/dtor, Initialize/_Detach, ShowActivity (the observe badge), _Refresh (the linked badge), hover/expand, opacities, Autorunner
// ★ AgentTabOverlay.Internal.h   - shared file-local helpers: StateColor/Glyph/Label, the summary-box renderers, time formatting, launch-CLI + clipboard (anonymous namespace, a per-TU copy)
//   AgentTabOverlay.Actions.cpp  - the hover action row: the folder (Open Path) button, the copy menu, and the shared CopySessionField action
//   AgentTabOverlay.Summary.cpp  - the pencil-toggled summary panel: build/render/load off-thread, the times bar, resize grips, wrap/truncate/whole-conversation, JUMP, session separators, copy-summary
// ======================================================================================
//
// Agentmaster: AgentTabOverlay file-local helpers (StateColor/Glyph/Label, the summary-box
// renderers RenderSummaryBox/RenderCodexSummary, time formatting, the launch-CLI + copy/clipboard
// helpers, ...). Factored out of AgentTabOverlay.cpp so the partial TUs (AgentTabOverlay.{cpp,
// Actions,Summary}.cpp) all share ONE copy. Kept in an ANONYMOUS namespace exactly as before
// (internal linkage, a per-TU copy) -- no behavior change. NOT standalone: include AFTER pch.h and
// the file-scope using-directives each AgentTabOverlay.*.cpp replicates (it relies on them, just as
// the original anonymous namespace relied on the using-directives above it).
#pragma once

#include "AgentClipboard.h" // RobustCopyTextToClipboard — the retry-looped Win32 writer CopyTextToClipboard routes through
#include "AgentMaster/SessionRegistry.h" // the recorded-predecessor + title lookups the conversation chain reads (thread-safe Get)
#include "AgentMaster/SessionStore.h" // GetStoredSessionTitle — the durable title of a session the registry does not know
#include "AgentMaster/TranscriptTurns.h" // CollectConversationUpstream / ConversationUpstream / RecordedPredecessorFn
#include "AgentMaster/SummaryConversation.h" // BuildSummaryConversation / CodexSummaryConversation — the conversation rows RenderSummaryBox renders

namespace
{
    // Geometric, monochrome glyphs only (match the Manager / Triage Board; no wide color emoji).
    constexpr const wchar_t* kDot = L"\x00B7"; // ·
    constexpr const wchar_t* kHourglass = L"\x23F3"; // ⏳
    // Summary-box section separator SENTINEL: the renderers emit this as a lone line; the DISPLAYED
    // panel turns each into a full-width Border rule (border to border, re-fills on resize), and the
    // COPYABLE summary turns each into a plain-text ─ rule. \x1F (ASCII Unit Separator) never occurs
    // in transcript content, so it's an unambiguous marker.
    constexpr wchar_t kSepMark = L'\x1F';
    // Agentmaster (the summary's conversation chain): the SESSION-separator sentinel. RenderSummaryBox
    // emits it as `\x1E<full session id>` on a line of its own, at the boundary between the last prompt of an
    // EARLIER session the current one continues and the first prompt of its successor — in the rows' time
    // order right after that last prompt ("the conversation up to here is <id>"); drawn newest first
    // (kSummaryListOrder, 2026-11-28) right ABOVE it, so the id names the part BELOW the rule. The displayed
    // panel turns each into a clickable rule naming the id's first 8 characters (a click copies the full id);
    // the copyable summary into a plain-text rule carrying the full id. Both lead the id with "fork " when
    // the session that continued it is a fork of it (SummarySeparatorLabel, read from the separator's row —
    // the line itself carries only the id). \x1E (ASCII Record Separator) never occurs in transcript content,
    // and a session id never contains it.
    constexpr wchar_t kSessionSepMark = L'\x1E';
    // Agentmaster (the summary's compaction lines, 2026-11-20): the COMPACTION-line sentinel. RenderSummaryBox
    // emits it as `\x1D<label>` on a line of its own wherever a /compact cut the conversation (a compaction row,
    // SummaryConversationRow::compactions; the label is SummaryCompactionLabel's: "compacted · auto · 923k→27k").
    // The displayed panel turns each into a dim labeled rule (not clickable: there is nothing to copy or jump
    // to), the copyable summary into a plain-text rule carrying the label. Unlike a session separator the line
    // carries its whole text, so neither needs its row back. \x1D (ASCII Group Separator) never occurs in
    // transcript content. The engine's renderer writes the same mark (ProcessInspect.h kSummaryCompactionMark),
    // which the rich hover card reads — one convention for every summary.
    constexpr wchar_t kCompactionMark = L'\x1D';
    static_assert(kCompactionMark == ::Agentmaster::kSummaryCompactionMark,
                  "the panel's compaction sentinel must be the engine renderer's: the hover card reads the engine's box with the same rule");

    // Summary-panel resize bounds (TAB_OVERLAY.md), as FRACTIONS of the pane. The panel is anchored
    // top-right: the left grip grows it leftward (width), the bottom grip downward (height). A 0 stored
    // fraction means "auto" — width capped at kSummaryDefWFrac (the original 20%), height content-driven
    // up to kSummaryDefMaxH. A drag pins an explicit fraction, clamped to these bands.
    constexpr double kSummaryMinWFrac = 0.08; // never thinner than 8% of the pane
    constexpr double kSummaryMaxWFrac = 0.50; // never wider than HALF the pane
    constexpr double kSummaryDefWFrac = 0.20; // the original 20% cap when unset (auto)
    constexpr double kSummaryMinHFrac = 0.06; // never shorter than 6% of the pane
    constexpr double kSummaryMaxHFrac = 0.75; // never taller than THREE-QUARTERS of the pane
    constexpr double kSummaryDefMaxH = 480.0; // the original auto-height cap (px), still capped at 0.75*pane

    // Summary-panel opacity uses EXACTLY the badge's values + mechanism (the overlay panel above —
    // _root.Opacity / _SetExpanded): dim at REST, bright on HOVER. Both are now per-instance members
    // (_restOpacity / _hoverOpacity), seeded from the GLOBAL AppSettings::tabOverlayRestOpacity /
    // tabOverlayHoverOpacity by the page (SetOverlayOpacities) — so the badge and its summary panel
    // always share the same configurable pair.

    SolidColorBrush Fill(uint8_t a, uint8_t r, uint8_t g, uint8_t b)
    {
        return SolidColorBrush{ ColorHelper::FromArgb(a, r, g, b) };
    }

    // Drive the window pointer cursor for the resize grips (no per-element cursor in this XAML
    // projection — ProtectedCursor needs a subclass; the Manager/Archive splitters do the same).
    void ApplyCursor(winrt::Windows::UI::Core::CoreCursorType type)
    {
        if (const auto w = winrt::Windows::UI::Core::CoreWindow::GetForCurrentThread())
        {
            w.PointerCursor(winrt::Windows::UI::Core::CoreCursor{ type, 0 });
        }
    }

    // Agentmaster: PointerExited is a BUBBLING routed event, so a hit-testable CHILD (an action button,
    // a selectable summary text run, the resize grip) raises its OWN exit that bubbles up to the badge/
    // panel root's PointerExited handler whenever the pointer merely crosses BETWEEN children, or off a
    // child back onto the root's own padding. A naive handler then dims the badge/panel WHILE the pointer
    // is still over it — and because the root never "re-enters" (it never actually left), it can stick dim
    // until the pointer leaves and returns. Returns true when the pointer is still inside `sender`'s OWN
    // bounds => the exit came from a child, so the handler can ignore it; a genuine leave samples at/outside
    // the edge => false. (Mirror of AgentManagerContent's PointerStillWithin — fully-qualify IInspectable
    // here to dodge the global ::IInspectable vs winrt ambiguity a free function has no member scope to break.)
    bool PointerWithin(const winrt::Windows::Foundation::IInspectable& sender, const PointerRoutedEventArgs& e)
    {
        const auto fe = sender.try_as<FrameworkElement>();
        if (!fe)
        {
            return false;
        }
        const auto p = e.GetCurrentPoint(fe).Position();
        constexpr double kEdge = 1.0; // treat the outermost ~1px as "left" so an edge-sampled real leave is never swallowed
        return p.X > kEdge && p.Y > kEdge && p.X < fe.ActualWidth() - kEdge && p.Y < fe.ActualHeight() - kEdge;
    }

    // Is SHIFT held right now? A summary-panel resize started with SHIFT down is LOCAL-only (this tab,
    // ephemeral — not persisted, not cross-tab-shared). CoreWindow is available in this app's XAML
    // islands (the splitter cursors above rely on it); if it's somehow absent, treat SHIFT as up so the
    // resize falls back to the shared/persisted default.
    bool IsShiftDown()
    {
        if (const auto w = winrt::Windows::UI::Core::CoreWindow::GetForCurrentThread())
        {
            const auto st = w.GetKeyState(winrt::Windows::System::VirtualKey::Shift);
            return (st & winrt::Windows::UI::Core::CoreVirtualKeyStates::Down) == winrt::Windows::UI::Core::CoreVirtualKeyStates::Down;
        }
        return false;
    }

    // Color-matched to the Triage Board — now via the ONE shared palette (AgentStatusColors.h, the
    // factoring the old hand-synced copy's comment promised), so the overlay badge and the
    // tab-strip status dot can never drift apart.
    Color StateColor(SessionState s)
    {
        return winrt::TerminalApp::implementation::AgentStatusColorFor(s);
    }

    const wchar_t* StateGlyph(SessionState s)
    {
        switch (s)
        {
        case SessionState::Running:
            return L"\x25CF"; // ●
        case SessionState::WaitingForInput:
            return L"\x25D0"; // ◐
        case SessionState::NeedsApproval:
            return L"\x26A0"; // ⚠
        case SessionState::Error:
            return L"\x2715"; // ✕
        case SessionState::Done:
            return L"\x2713"; // ✓
        case SessionState::Idle:
        default:
            return L"\x25CB"; // ○
        }
    }

    const wchar_t* StateLabel(SessionState s)
    {
        switch (s)
        {
        case SessionState::Running:
            return L"running";
        case SessionState::WaitingForInput:
            return L"waiting";
        case SessionState::NeedsApproval:
            return L"needs-approval";
        case SessionState::Error:
            return L"error";
        case SessionState::Done:
            return L"done";
        case SessionState::Idle:
        default:
            return L"idle";
        }
    }

    // The badge's word for a Tests Autorunner mode: "Paused" (Off) or "Auto" (Full). It is the engine's
    // ONE display-name table (AutorunnerModeDisplayName, SessionModels.h), so the badge, the Manager's
    // header toggle, the board tooltip and the cog can never show different words for one mode. (It
    // returned Off / Semi / Full until the SemiAuto mode was removed on 2026-10-09.)
    //   m       — the mode.
    //   returns — a static string, never null.
    const wchar_t* ModeLabel(AutorunnerMode m)
    {
        return ::Agentmaster::AutorunnerModeDisplayName(m);
    }

    // What row 1's mode button appends to the session's own mode word while the Prompt Queue Runner is
    // paused for EVERY session (the Agent Manager toolbar's "Pause Prompt Queue Runner" button —
    // Scheduler::GlobalPaused): "Auto (Off globally)", "Paused (Off globally)",
    // "Paused -> Auto (Off globally)". The wording is the user's own (2026-10-09). It says "Off", not
    // "Paused", on purpose: "Paused" is already the word for the session's OWN mode, and
    // "Paused (Paused globally)" would not tell the two apart. The leading space belongs to the
    // constant, so the button's text is always <mode word> + this, with no separator to forget.
    constexpr const wchar_t* kOffGloballySuffix = L" (Off globally)";

    // Agentmaster (TAB_OVERLAY row 3): a one-line preview of a queued prompt — its FIRST line, capped
    // at `maxChars` characters, a trailing "..." whenever there is more than what's shown. The rule
    // itself now lives in the engine as ::Agentmaster::PromptPreviewLine (SessionModels.h, PURE +
    // unit-tested), because the completion TOAST's line 3 previews a prompt the same way (its own
    // cap, same semantics — NOTIFICATIONS.md §3) and two hand-kept copies would drift. Kept as a
    // named local so this TU's call sites read unchanged.
    std::wstring FirstLinePreview(const std::wstring& text, size_t maxChars)
    {
        return ::Agentmaster::PromptPreviewLine(text, maxChars);
    }

    // A short confirmation chime for a completed row-3 action (copy / open). Async so it never blocks
    // the UI thread; SystemAsterisk is the soft Windows notification sound. Best-effort (silent if the
    // user has system sounds off). winmm is already in the link (TerminalPaneContent's WarningBell).
    void PlayActionSound()
    {
        ::PlaySoundW(L"SystemAsterisk", nullptr, SND_ALIAS | SND_ASYNC);
    }

    // Put text on the system clipboard (row 3's copy menu, incl. the shared CopySessionField behind
    // the Triage Board's Copy submenu). Routes through the robust, retry-looped Win32 writer
    // (AgentClipboard.h) rather than the WinRT Clipboard (SetContent/Flush): the latter opens the OLE
    // clipboard once with NO retry, so it silently LOST the copy whenever the FOCUSED terminal tab was
    // an active clipboard user contending for it (the "Copy Summary does not work well in a focused
    // tab" report — every copy here shared that flaw). Call on the UI thread. Plays the confirmation
    // chime only once the copy ACTUALLY lands (a genuine failure — clipboard wedged past the ~10s
    // backoff — is silent, matching reality). Best-effort.
    void CopyTextToClipboard(const std::wstring& text)
    {
        if (winrt::TerminalApp::implementation::RobustCopyTextToClipboard(text))
        {
            PlayActionSound(); // "copy is done" feedback (every row-3 copy routes through here)
        }
    }

    // Collect the user's live text selection across the summary panel (title / times line / body runs are
    // IsTextSelectionEnabled). An unselected / non-selectable TextBlock returns an empty SelectedText, so a
    // blind recursive collect picks up exactly what's selected; XAML selection can't span TextBlocks, but
    // we newline-join defensively. Recurse Panels / Borders / ContentControls so the nested layout works.
    void SummaryCollectSelectedText(const winrt::Windows::UI::Xaml::UIElement& el, std::wstring& out)
    {
        if (!el)
        {
            return;
        }
        if (const auto tb = el.try_as<TextBlock>())
        {
            const auto sel = tb.SelectedText();
            if (!sel.empty())
            {
                if (!out.empty())
                {
                    out += L"\n";
                }
                out += std::wstring{ sel };
            }
            return;
        }
        if (const auto panel = el.try_as<Panel>())
        {
            for (const auto& child : panel.Children())
            {
                SummaryCollectSelectedText(child, out);
            }
            return;
        }
        if (const auto border = el.try_as<Border>())
        {
            SummaryCollectSelectedText(border.Child(), out);
            return;
        }
        if (const auto cc = el.try_as<ContentControl>())
        {
            SummaryCollectSelectedText(cc.Content().try_as<winrt::Windows::UI::Xaml::UIElement>(), out);
            return;
        }
    }

    // Open a directory via explorer.exe OFF the UI thread (ShellExecuteExW may block; SEE_MASK_NOASYNC
    // makes it safe off the main thread — the AppActionHandlers idiom). The user asked specifically for
    // explorer.exe, so launch it with the (quoted) path as its argument. Best-effort.
    winrt::fire_and_forget OpenPathInExplorerAsync(std::wstring dir)
    {
        co_await winrt::resume_background();
        const std::wstring args = L"\"" + dir + L"\"";
        SHELLEXECUTEINFOW seInfo{ 0 };
        seInfo.cbSize = sizeof(seInfo);
        seInfo.fMask = SEE_MASK_NOASYNC;
        seInfo.lpVerb = L"open";
        seInfo.lpFile = L"explorer.exe";
        seInfo.lpParameters = args.c_str();
        seInfo.nShow = SW_SHOWNORMAL;
        LOG_IF_WIN32_BOOL_FALSE(ShellExecuteExW(&seInfo));
    }

    // The REAL launch command for a session's agent — "the one the tab had / would use", the full
    // thing with hooks (NOT a toy `--resume <id>`). For the session's OWN agent we return its LIVE
    // process commandline (read from the PEB: the exact claude.exe/codex.exe invocation, with the
    // full path, --settings <hooks>, --dangerously-skip-permissions, --session-id/--resume, ...).
    // For the OTHER agent (or when the pid isn't known yet) we reproduce what Agentmaster WOULD use
    // to launch that agent in this dir, via the SAME builders the launch/restore path uses.
    std::wstring BuildLaunchCli(const SessionInfo& s, bool wantCodex)
    {
        const bool ownCodex = (s.kind == AgentKind::Codex);
        auto& eng = ::Agentmaster::SharedEngine();
        if (wantCodex == ownCodex && s.pid)
        {
            const std::wstring live = ::Agentmaster::ReadProcessCommandLine(s.pid);
            if (!live.empty())
            {
                return live; // exactly the command this tab is running
            }
        }
        if (wantCodex)
        {
            const std::wstring resumeUuid = ownCodex ? s.codexSessionId : std::wstring{};
            return ::Agentmaster::BuildCodexCommandline(resumeUuid, {}, eng.codexExePath);
        }
        const std::wstring settingsPath = ::Agentmaster::ToForwardSlashes(::Agentmaster::AgentmasterStateDir() + L"\\hooks-settings.json");
        const bool skipPerms = ::Agentmaster::LoadAppSettings().skipPermissions;
        const bool resume = !ownCodex && !s.id.empty() && ::Agentmaster::ClaudeConversationExists(s.id);
        const std::wstring id = (!ownCodex && !s.id.empty()) ? s.id : ::Agentmaster::NewSessionId();
        return ::Agentmaster::BuildClaudeCommandline(settingsPath, id, resume, skipPerms, {}, eng.claudeExePath);
    }

    // Make a copied launch CLI paste-and-run in PowerShell (the Windows 11 default shell). A launch
    // command line begins with the exe as a "quoted path" (BuildLaunchCli / the live PEB commandline
    // quote it — needed for spaces + how ConPTY feeds CreateProcessW). PowerShell parses a statement
    // that STARTS with a "quoted string" in EXPRESSION mode (a string literal), so the next bare token
    // (--dangerously-skip-permissions) is "Unexpected token" and the paste fails to run. Prefixing the
    // call operator `&` forces command mode, so the exe is invoked and the rest are its arguments.
    // Applied ONLY when the command opens with a quote — a bare `claude ...` / `codex ...` / `cmd /c ...`
    // (empty-launcher fallbacks) already pastes fine and is left untouched. (cmd.exe users drop the `&`;
    // we bias to PowerShell as the Windows-native default.)
    inline std::wstring PwshRunnable(std::wstring cli)
    {
        const auto first = cli.find_first_not_of(L" \t");
        if (first != std::wstring::npos && cli[first] == L'"')
        {
            cli.insert(0, L"& ");
        }
        return cli;
    }

    // Resolve a session's transcript OFF the UI thread (the claude glob is shallow, but the codex
    // rollout glob recurses the date-sharded sessions tree), read it into a plain-text conversation
    // (user + assistant TEXT only — no tools/results/thinking), then hop back to `disp` to copy
    // (WinRT Clipboard is UI-thread only). No-op when there is no transcript / nothing to copy.
    // `followup` selects the "Transcript Followup" render (ReadConversationFollowupText — the
    // per-turn ❯ user + ● final-reply brief with its legend header, AgentCopyActions.h code 8)
    // instead of the classic whole-transcript "User:/Assistant:" text (code 5).
    // `forkParentId` (Claude only; empty otherwise) is the session's fork source: a fork with no
    // messages of its own yet has no transcript, so its source's is copied — the conversation the fork
    // holds until its first message (ResolveClaudeDisplayTranscript). Plain text, so no note is added.
    winrt::fire_and_forget CopyConversationAsync(winrt::Windows::System::DispatcherQueue disp, bool codex, std::wstring claudeId, std::wstring codexId, std::wstring forkParentId, bool followup = false)
    {
        // Agentmaster (contained): an exception escaping this fire_and_forget == winrt::terminate() ==
        // the whole app dies. ReadConversationText self-contains, but the glue (the whole-conversation
        // capture COPY into the TryEnqueue lambda can be tens of MB — a std::bad_alloc candidate on the
        // same huge transcripts that drove the v0.6.x resume crash-loop) did not. Degrade to no-copy.
        try
        {
            co_await winrt::resume_background();
            std::wstring path;
            if (codex)
            {
                if (!codexId.empty())
                {
                    path = ::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), codexId);
                }
            }
            else
            {
                // The session's own transcript, else (a fork with no messages yet) its fork source's.
                path = ::Agentmaster::ResolveClaudeDisplayTranscript(claudeId, forkParentId).path;
            }
            if (path.empty())
            {
                co_return; // no transcript yet (never prompted)
            }
            const std::wstring convo = followup ? ::Agentmaster::ReadConversationFollowupText(path, codex, 0 /* whole file */) :
                                                 ::Agentmaster::ReadConversationText(path, codex, 0 /* whole file */);
            if (convo.empty() || !disp)
            {
                co_return;
            }
            disp.TryEnqueue([convo]() { CopyTextToClipboard(convo); });
        }
        catch (...)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained CopyConversationAsync throw (no crash)\n");
        }
    }

    // The project-folder name = basename(dirname(transcriptPath)) — session-end.js getFolderName.
    std::wstring FolderFromTranscriptPath(const std::wstring& p)
    {
        const auto s1 = p.find_last_of(L"/\\");
        if (s1 == std::wstring::npos)
        {
            return {};
        }
        const std::wstring dir = p.substr(0, s1);
        const auto s2 = dir.find_last_of(L"/\\");
        return s2 == std::wstring::npos ? dir : dir.substr(s2 + 1);
    }

    // Escape a message for the summary box, then optionally truncate. Newline handling has two modes:
    //  - wrapNewlines == false (default, the session-end.js look): collapse to ONE line — real newlines
    //    become a literal "\n", tabs a literal "\t".
    //  - wrapNewlines == true: PRESERVE the message's real newlines (and tabs) so a multi-line prompt
    //    reads as multiple lines in the panel. \r is dropped either way (CRLF -> LF).
    // Truncation is governed by `truncate` (the GLOBAL summaryPanelTruncate toggle):
    //  - truncate == true (default): cap each message — 6 lines if wrapped (the 7th line onward becomes
    //    "..."), else 500 chars (overflow becomes "...") for the one-line view. The panel scrolls + is
    //    height-capped, so the bound is about per-message readability, not layout safety.
    //  - truncate == false: show the WHOLE message, no cap.
    std::wstring SummaryEscapeMsg(const std::wstring& m, bool wrapNewlines, bool truncate)
    {
        // Collapse an embedded table in BOTH wrap modes — drop its horizontal
        // rule rows ("├────┼────┤" / "|---|---|") and de-frame its data rows ("│ Name │ Age │" ->
        // "Name · Age") — so the box-drawing noise doesn't bury the content (ProcessInspect::
        // StripSummaryTableRules). The panel is narrow (~20% pane width by default), so a wide table
        // can't render aligned there even in wrap-ON; it just wraps into noise, and de-framing is
        // strictly more readable. Wrap mode now only governs how the de-framed rows' newlines render:
        // real multi-line (wrapNewlines) vs a literal "\n" on one line. Non-table prose passes
        // through StripSummaryTableRules verbatim, so wrap-ON's multi-line prose is unaffected.
        const std::wstring stripped = ::Agentmaster::StripSummaryTableRules(m);
        std::wstring esc;
        for (const wchar_t ch : stripped)
        {
            if (ch == L'\n')
                esc += wrapNewlines ? L"\n" : L"\\n";
            else if (ch == L'\r')
                ; // dropped (CRLF -> LF)
            else if (ch == L'\t')
                esc += wrapNewlines ? L"\t" : L"\\t";
            else
                esc += ch;
        }
        if (!truncate)
        {
            return esc; // show everything (the default)
        }
        if (wrapNewlines)
        {
            // Keep at most 6 lines; a 7th (or beyond) collapses to a trailing "..." line.
            size_t seen = 0;
            size_t sixthNl = std::wstring::npos;
            for (size_t i = 0; i < esc.size(); ++i)
            {
                if (esc[i] == L'\n' && ++seen == 6)
                {
                    sixthNl = i;
                    break;
                }
            }
            if (sixthNl != std::wstring::npos)
            {
                // Only elide if there's real content past line 6 — a bare trailing newline (6 lines + an
                // empty remainder) shouldn't sprout a misleading "..." line.
                const bool hasMore = esc.find_first_not_of(L" \t\r\n", sixthNl + 1) != std::wstring::npos;
                esc.erase(sixthNl); // drop the 6th newline + everything after -> keep 6 lines
                if (hasMore)
                {
                    esc += L"\n...";
                }
            }
        }
        else if (esc.size() > 500)
        {
            esc = esc.substr(0, 500) + L"...";
        }
        return esc;
    }

    // ---- "ago" timing for the summary panel's times line (age / last user msg / last activity) ----
    // All timestamps are UTC; "now" is UTC too, so deltas are correct regardless of local TZ.
    constexpr uint64_t kFtEpoch1970 = 116444736000000000ULL; // 100ns ticks 1601-01-01 -> 1970-01-01

    int64_t NowUnixMs()
    {
        FILETIME ft{};
        ::GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        return static_cast<int64_t>((u.QuadPart - kFtEpoch1970) / 10000ULL);
    }

    // Parse "YYYY-MM-DDThh:mm:ss[...]" (the transcript entry.timestamp, UTC) -> unix ms. 0 if unparseable.
    int64_t IsoToUnixMs(const std::wstring& iso)
    {
        if (iso.size() < 19)
        {
            return 0;
        }
        const auto num = [&](size_t pos, int len) -> int {
            int v = 0;
            for (int k = 0; k < len; ++k)
            {
                const wchar_t c = iso[pos + k];
                if (c < L'0' || c > L'9')
                {
                    return -1;
                }
                v = v * 10 + (c - L'0');
            }
            return v;
        };
        const int y = num(0, 4), mo = num(5, 2), d = num(8, 2), h = num(11, 2), mi = num(14, 2), s = num(17, 2);
        if (y < 1970 || mo < 1 || d < 1 || h < 0 || mi < 0 || s < 0)
        {
            return 0;
        }
        SYSTEMTIME st{};
        st.wYear = static_cast<WORD>(y);
        st.wMonth = static_cast<WORD>(mo);
        st.wDay = static_cast<WORD>(d);
        st.wHour = static_cast<WORD>(h);
        st.wMinute = static_cast<WORD>(mi);
        st.wSecond = static_cast<WORD>(s);
        FILETIME ft{};
        if (!::SystemTimeToFileTime(&st, &ft))
        {
            return 0;
        }
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        return static_cast<int64_t>((u.QuadPart - kFtEpoch1970) / 10000ULL);
    }

    // Compact "ago" from a unix-ms instant to now: 2d4h12m / 4h12m / 34m / 1m13s / 45s. "" if ms<=0.
    std::wstring FormatAgoMs(int64_t tsUnixMs)
    {
        if (tsUnixMs <= 0)
        {
            return {};
        }
        int64_t sec = (NowUnixMs() - tsUnixMs) / 1000;
        if (sec < 0)
        {
            sec = 0;
        }
        const int64_t d = sec / 86400, h = (sec / 3600) % 24, m = (sec / 60) % 60, s = sec % 60;
        const auto n = [](int64_t v) { return std::to_wstring(v); };
        if (d > 0)
        {
            return n(d) + L"d" + n(h) + L"h" + n(m) + L"m";
        }
        if (h > 0)
        {
            return n(h) + L"h" + n(m) + L"m";
        }
        if (m >= 10)
        {
            return n(m) + L"m";
        }
        if (m > 0)
        {
            return n(m) + L"m" + n(s) + L"s";
        }
        return n(s) + L"s";
    }

    // The one-line times summary: "age 2d4h12m, last user msg 34m, last activity 1m13s". Each part is
    // omitted when its instant is unknown (ms<=0) — so a never-prompted session shows just age, etc.
    std::wstring FormatTimesLine(int64_t createdMs, int64_t lastUserMs, int64_t lastActivityMs)
    {
        std::wstring o;
        const auto add = [&](const wchar_t* label, int64_t ms) {
            const std::wstring ago = FormatAgoMs(ms);
            if (ago.empty())
            {
                return;
            }
            if (!o.empty())
            {
                o += L", ";
            }
            o += label;
            o += L" ";
            o += ago;
        };
        add(L"age", createdMs);
        add(L"last user msg", lastUserMs);
        add(L"last activity", lastActivityMs);
        return o;
    }

    // Agentmaster (the summary's conversation chain): the conversation-list row type (AgentMaster/
    // SummaryConversation.h — engine-owned so the harness tests its builder), under a short local name for
    // the helpers below.
    using SummaryRow = ::Agentmaster::SummaryConversationRow;

    // Agentmaster (the summary's conversation chain): the recorded-predecessor lookup the chain follows
    // (TranscriptTurns.h RecordedPredecessorFn) — the /clear predecessor or /handover origin Agentmaster
    // stored on a session's record (SessionInfo::continuedFromId / continuedVia). Holds the registry BY
    // shared_ptr, so the lookup stays valid on the background thread the chain walk runs on.
    //   registry — the process-wide session registry; null reads as "nothing recorded" for every session.
    // Returns the lookup: nullopt for an unknown session or one with no recorded link. The lookup never
    // throws beyond std::bad_alloc (SessionRegistry::Get copies one record under its lock).
    ::Agentmaster::RecordedPredecessorFn MakeRecordedPredecessorLookup(std::shared_ptr<::Agentmaster::SessionRegistry> registry)
    {
        return [registry = std::move(registry)](const std::wstring& sessionId) -> std::optional<::Agentmaster::RecordedPredecessor> {
            if (!registry)
            {
                return std::nullopt;
            }
            const auto s = registry->Get(sessionId);
            if (!s || s->continuedFromId.empty())
            {
                return std::nullopt;
            }
            return ::Agentmaster::RecordedPredecessor{ s->continuedFromId, s->continuedVia };
        };
    }

    // Agentmaster (the summary's conversation chain): the title an EARLIER session of the chain is named by
    // on its separator — Agentmaster's own title when the registry knows the session (the ONE title of
    // Rule #11: tab == Explorer name == persisted title), else the durable per-session title store (a
    // session renamed from the Sessions page while closed), else "" (the caller then uses the
    // transcript's own custom/AI title). Safe off the UI thread (thread-safe registry; a file read).
    //   registry  — the session registry (may be null).
    //   sessionId — the earlier session.
    // Returns the title, or "". Never throws beyond std::bad_alloc.
    std::wstring SummarySessionTitleOf(const std::shared_ptr<::Agentmaster::SessionRegistry>& registry, const std::wstring& sessionId)
    {
        if (registry)
        {
            if (const auto s = registry->Get(sessionId); s && !s->title.empty())
            {
                return s->title;
            }
        }
        return ::Agentmaster::GetStoredSessionTitle(sessionId);
    }

    // Render the session-end.js box, adapted to the narrow (20%) summary panel: the same labels +
    // section dividers + mapping, but wrapped (no fixed-width rules). plan-start/plan-end override the
    // header glyph+label; otherwise the live state glyph+label (passed in) is used.
    //
    // `full` picks the audience:
    //  - full=false (the DISPLAYED panel): omit everything the link badge (overlay panel 1) ALREADY
    //    shows — the live-state header (kept only for the plan-start/plan-end signal, which the badge
    //    does NOT show), the session id, Dir, Folder, the launch/resume CLI, and Branch. What's left is
    //    the value-add: Parent/Plan, Duration, Tasks, Messages, Skills Loaded, Files Created/Edited/Read.
    //  - full=true (the COPYABLE "Summary" — copy menu): the COMPLETE box, including everything trimmed
    //    above (id + resume CLI + Dir + Folder + Branch + the state header), so a copy loses nothing.
    // Agentmaster (the summary's conversation chain): `conversation` (BuildSummaryConversation) IS the
    // Messages section — every prompt numbered 1..N as ONE conversation, each earlier session closed by a
    // `kSessionSepMark + <full id>` line. It replaced the former per-segment "Previous session N" blocks.
    // Agentmaster (the summary's message order, 2026-11-28): `order` is the end of the conversation the Messages
    // section starts with — both callers (the displayed panel, _LoadSummaryAsync, and the copy, CopySummaryAsync)
    // pass ::Agentmaster::kSummaryListOrder, NEWEST FIRST: the rows (kept in time order) are walked from the last to
    // the first, the top line is the latest prompt, and the numbers count down to 1 — every prompt keeps the number
    // it has in time order, so "Copy prompt N" and the ▸ jump still name it by that number. A separator or compaction
    // row walks in the same mirror, so it still sits between the same two prompts (above the earlier part, now).
    // Whoever matches the lines back to their rows walks the rows in this same order (SummaryDisplayIndex).
    //   a .. truncate — as documented above (`full` the audience, `wrapNewlines` / `truncate` the GLOBAL toggles).
    //   conversation  — the Messages rows, in time order (the order BuildSummaryConversation builds them in).
    //   order         — which end of the Messages list is drawn on top.
    // Returns the box text, sentinel lines included (the display and the copy each turn them into rules). Throws
    // std::bad_alloc only; its callers contain it (a fire_and_forget each).
    std::wstring RenderSummaryBox(const SessionSummary& a, const std::wstring& id, const std::wstring& cwd, const std::wstring& transcriptPath, const std::wstring& resumeCmd, const std::wstring& liveGlyph, const std::wstring& liveLabel, const std::wstring& planFile, bool full, bool wrapNewlines, bool truncate, const std::vector<SummaryRow>& conversation, ::Agentmaster::SummaryMessageOrder order)
    {
        std::wstring glyph = liveGlyph, label = liveLabel;
        const bool isPlan = a.hasPlanContent || a.hasExitPlanMode;
        if (a.hasPlanContent)
        {
            glyph = L"\U0001F680"; // 🚀
            label = L"plan-start";
        }
        else if (a.hasExitPlanMode)
        {
            glyph = L"\U0001F4CB"; // 📋
            label = L"plan-end";
        }

        std::wstring o;
        const auto line = [&o](const std::wstring& s) { o += s; o += L"\n"; };
        // A section divider: a lone sentinel line, suppressed at the very top (a leading rule with
        // nothing above it reads as a stray bar). The display turns it into a full-width Border rule.
        const auto sep = [&o]() { if (!o.empty()) { o += kSepMark; o += L"\n"; } };

        // Header: full => always (live state / plan). UI => only the plan-start/plan-end signal (the
        // badge already shows the live state, so a non-plan header would just duplicate it).
        if (full || isPlan)
        {
            line(glyph + L"  " + label);
        }
        if (full)
        {
            line(id);
        }
        if (a.hasPlanContent && !a.parentSessionId.empty())
        {
            line(L"Parent: " + a.parentSessionId);
            if (!planFile.empty())
            {
                line(L"Plan:   " + planFile);
            }
        }
        else if (!planFile.empty())
        {
            line(L"Plan:   " + planFile);
        }
        if (full)
        {
            line(L"Dir:    " + cwd);
            if (const std::wstring folder = FolderFromTranscriptPath(transcriptPath); !folder.empty())
            {
                line(L"Folder: " + folder);
            }
            line(L"Resume: " + resumeCmd);
        }
        if (full && !a.branch.empty())
        {
            line(L"Branch: " + a.branch);
        }
        if (a.tasksCompleted > 0 || a.tasksPending > 0)
        {
            line(L"Tasks:  " + std::to_wstring(a.tasksCompleted) + L" done / " + std::to_wstring(a.tasksPending) + L" pending");
        }
        // Agentmaster: the Claude Code idle RECAP, rendered as its own section directly BELOW the times
        // line (panel 1's age/last-user-msg/last-activity bar, drawn above this box) and ABOVE the user
        // messages — the "where we are / what's next" header over the prompt history. Honors the wrap /
        // truncate toggles like a message body. Present in the displayed panel (full=false) and the
        // copyable Summary (full=true).
        if (!a.awaySummary.empty())
        {
            sep();
            line(L"Recap: " + SummaryEscapeMsg(a.awaySummary, wrapNewlines, /*truncate*/ false)); // label INLINE; the recap is ALWAYS shown in FULL (never capped by the truncate toggle — only the numbered messages honor it)
        }
        // Agentmaster (the summary's conversation chain): the Messages section IS the conversation — every
        // prompt of the whole conversation (or, with the ⏮ toggle off, of the part after the last /compact)
        // numbered 1..N as ONE conversation: the numbers keep counting across sessions, and each earlier
        // session the current one continues is closed by a lone `kSessionSepMark + <full id>` line. The
        // display turns that line into a clickable rule naming the id's first 8 characters; the copy into a
        // plain rule with the full id (both led by "fork " after a fork's parent — the row's continuedBy,
        // not this line, carries the link). Every prompt honors the wrap/truncate toggles alike — an earlier
        // session's prompt reads exactly like this session's. Each point a /compact cut the conversation is a
        // lone `kCompactionMark + <label>` line (the summary's compaction lines), which takes no number.
        // The rows are walked in `order` (SummaryDisplayIndex): NewestFirst starts with the LAST row, and the numbers
        // start at the prompt count and count down (SummaryMessageNumbering), so each prompt still shows the number
        // OldestFirst gives it.
        if (!conversation.empty())
        {
            sep();
            const size_t count = conversation.size();
            const ::Agentmaster::SummaryNumbering numbering = ::Agentmaster::SummaryMessageNumbering(::Agentmaster::SummaryConversationPromptCount(conversation), order);
            int n = numbering.first;
            for (size_t k = 0; k < count; ++k)
            {
                const SummaryRow& row = conversation[::Agentmaster::SummaryDisplayIndex(k, count, order)];
                // A compaction row first: its text and sessionId are empty, so the prompt branch below would
                // number it as an empty prompt.
                if (!row.compactions.empty())
                {
                    o += kCompactionMark;
                    o += ::Agentmaster::SummaryCompactionLabel(row.compactions);
                    o += L"\n";
                    continue;
                }
                if (!row.sessionId.empty())
                {
                    o += kSessionSepMark;
                    o += row.sessionId;
                    o += L"\n";
                    continue;
                }
                line(L" " + std::to_wstring(n) + L". " + SummaryEscapeMsg(row.text, wrapNewlines, truncate));
                n += numbering.step;
            }
        }
        // De-duplicate the file lists so each path appears in exactly ONE section. Precedence is
        // Created > Edited > Read: a file that was read AND edited shows ONLY under Edited (the
        // "edited takes over read" rule — keep the edit, drop the read), and a created file never
        // also shows as edited or read. Files compare on a normalized key (ASCII case-folded +
        // forward-slashed) so the same path collapses across sections even if its casing/separators
        // differ; the ORIGINAL string is displayed. Within-list repeats are dropped too.
        const auto fileKey = [](const std::wstring& p) {
            std::wstring k;
            k.reserve(p.size());
            for (wchar_t c : p)
            {
                if (c == L'\\')
                {
                    c = L'/';
                }
                else if (c >= L'A' && c <= L'Z')
                {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
                k.push_back(c);
            }
            return k;
        };
        std::unordered_set<std::wstring> createdKeys, editedKeys;
        for (const auto& f : a.filesCreated)
        {
            createdKeys.insert(fileKey(f));
        }
        for (const auto& f : a.filesEdited)
        {
            editedKeys.insert(fileKey(f));
        }
        std::vector<std::wstring> readShown, editedShown;
        {
            std::unordered_set<std::wstring> seen;
            for (const auto& f : a.filesRead)
            {
                const auto k = fileKey(f);
                if (createdKeys.count(k) || editedKeys.count(k) || !seen.insert(k).second)
                {
                    continue; // Edited/Created take over Read; drop within-list repeats
                }
                readShown.push_back(f);
            }
        }
        {
            std::unordered_set<std::wstring> seen;
            for (const auto& f : a.filesEdited)
            {
                const auto k = fileKey(f);
                if (createdKeys.count(k) || !seen.insert(k).second)
                {
                    continue; // Created takes over Edited; drop within-list repeats
                }
                editedShown.push_back(f);
            }
        }
        // Agentmaster: the artifacts block renders Skills Loaded first, then Files Created / Edited /
        // Read (this order deliberately, per the summary reorder). Skills have no file de-dup concern
        // (separate namespace); the file sections use the Created>Edited>Read de-dup computed above.
        if (!a.skillsLoaded.empty())
        {
            sep();
            line(L"Skills Loaded:");
            for (const auto& s : a.skillsLoaded)
            {
                line(L"* " + s);
            }
        }
        if (!a.filesCreated.empty())
        {
            sep();
            line(L"Files Created:");
            for (const auto& f : a.filesCreated)
            {
                line(L"* " + f);
            }
        }
        if (!editedShown.empty())
        {
            sep();
            line(L"Files Edited:");
            for (const auto& f : editedShown)
            {
                line(L"* " + f);
            }
        }
        if (!readShown.empty())
        {
            sep();
            line(L"Files Read:");
            for (const auto& f : readShown)
            {
                line(L"* " + f);
            }
        }
        while (!o.empty() && o.back() == L'\n')
        {
            o.pop_back();
        }
        return o;
    }

    // Codex: a reduced box from the rollout (the rollout exposes no tool files / tasks) — model /
    // effort / sandbox, branch, and the human prompts. Same `full` split as RenderSummaryBox: the UI
    // panel (full=false) shows ONLY the value-add the badge doesn't (the prompts), since the badge
    // already carries state / model·effort / branch; the copyable Summary (full=true) is the complete
    // box (header + id + Dir + Folder + Resume + Model + Branch + prompts).
    // Agentmaster (the summary's message order, 2026-11-28): `order` — both callers pass
    // ::Agentmaster::kSummaryListOrder, NEWEST FIRST: the rollout's prompts are walked from the last to the first
    // (SummaryDisplayIndex) and numbered down to 1, each keeping the number the rollout's order gives it — the rows
    // CodexSummaryConversation built (in the rollout's order) are matched back to these lines in this same order.
    // Returns the box text. Throws std::bad_alloc only; its callers contain it (a fire_and_forget each).
    std::wstring RenderCodexSummary(const CodexRolloutInfo& info, const std::wstring& id, const std::wstring& cwd, const std::wstring& transcriptPath, const std::wstring& resumeCmd, const std::wstring& liveGlyph, const std::wstring& liveLabel, bool full, bool wrapNewlines, bool truncate, ::Agentmaster::SummaryMessageOrder order)
    {
        std::wstring o;
        const auto line = [&o](const std::wstring& s) { o += s; o += L"\n"; };
        const auto sep = [&o]() { if (!o.empty()) { o += kSepMark; o += L"\n"; } };

        if (full)
        {
            line(liveGlyph + L"  " + liveLabel + L"  \x00B7 codex");
            line(id);
            line(L"Dir:    " + cwd);
            if (const std::wstring folder = FolderFromTranscriptPath(transcriptPath); !folder.empty())
            {
                line(L"Folder: " + folder);
            }
            line(L"Resume: " + resumeCmd);
            std::wstring me;
            const auto add = [&me](const std::wstring& p) { if (!p.empty()) { if (!me.empty()) me += L" \x00B7 "; me += p; } };
            add(info.model);
            add(info.effort);
            add(info.sandbox);
            if (!me.empty())
            {
                line(L"Model:  " + me);
            }
            if (!info.gitBranch.empty())
            {
                line(L"Branch: " + info.gitBranch);
            }
        }
        if (!info.userPrompts.empty())
        {
            sep();
            // In `order`: NewestFirst puts the latest prompt on top and counts the numbers down to 1.
            const size_t count = info.userPrompts.size();
            const ::Agentmaster::SummaryNumbering numbering = ::Agentmaster::SummaryMessageNumbering(static_cast<int>(count), order);
            int i = numbering.first;
            for (size_t k = 0; k < count; ++k)
            {
                line(L" " + std::to_wstring(i) + L". " + SummaryEscapeMsg(info.userPrompts[::Agentmaster::SummaryDisplayIndex(k, count, order)], wrapNewlines, truncate));
                i += numbering.step;
            }
        }
        while (!o.empty() && o.back() == L'\n')
        {
            o.pop_back();
        }
        return o;
    }

    // Copy the FULL textual session summary (the complete session-end.js box — id + resume CLI + Dir +
    // Folder + Branch + Model + Duration + Tasks + Messages + Files, i.e. everything the DISPLAYED panel
    // trims because the badge already shows it). Mirrors CopyConversationAsync: resolve + analyze OFF the
    // UI thread, render full=true, then hop back to copy. No-op if there's no transcript / nothing to copy.
    // Agentmaster (the summary's conversation chain): the Messages are ALWAYS the whole conversation (the
    // ⏮ toggle governs only the panel — a copy loses nothing), each earlier session closed by a plain
    // "──── <full session id> ────" rule ("──── fork <full session id> ────" when the session that continued
    // it is a fork of it, the panel's rule by the same SummarySeparatorLabel). `registry` feeds the recorded
    // /clear + /handover links and the earlier sessions' titles; null = on-disk links only.
    // Agentmaster (the summary's message order, 2026-11-28 — the owner's pick "Everywhere"): the copied Messages
    // read like the panel they were copied from, NEWEST FIRST (::Agentmaster::kSummaryListOrder) — the latest prompt
    // on top, the numbers counting down to 1, each prompt keeping its number; the plain rules land mirrored with it.
    // `forkParentId` (Claude only; empty otherwise) is the session's fork source: a fork with no messages
    // of its own yet has no transcript, so its source's is summarized instead — exactly what the panel
    // shows for it (_LoadSummaryAsync), so Copy Summary is no longer a silent dead click on a fresh fork.
    winrt::fire_and_forget CopySummaryAsync(winrt::Windows::System::DispatcherQueue disp, bool codex, std::wstring claudeId, std::wstring codexId, std::wstring forkParentId, std::wstring cwd, std::wstring resumeCmd, std::wstring glyph, std::wstring label, bool wrapNewlines, bool truncate, std::shared_ptr<::Agentmaster::SessionRegistry> registry)
    {
        // Agentmaster (contained): an exception escaping this fire_and_forget == winrt::terminate() ==
        // the whole app dies. The heavy helpers (analyze / upstream walk / plan-file) self-contain now, but
        // this lane's own glue — the conversation build, the times+box concat, the sentinel
        // rewrite, the full-box capture COPY into TryEnqueue, and the OVERLAY-LOCAL RenderSummaryBox /
        // RenderCodexSummary (independent implementations, NOT the wrapped shared renderers) — did
        // not: a std::bad_alloc on the same huge transcripts that drove the v0.6.x resume crash-loop
        // would have killed the app on a Copy-Summary click. Degrade to no-copy + a log line.
        try
        {
        co_await winrt::resume_background();
        const std::wstring id = codex ? codexId : claudeId;
        std::wstring path;
        if (codex)
        {
            if (!codexId.empty())
            {
                path = ::Agentmaster::ResolveCodexRolloutPathIn(::Agentmaster::CodexDefaultHome(), codexId);
            }
        }
        else
        {
            // The session's own transcript, else (a fork with no messages yet) its fork source's — the
            // panel's rule, so the copy matches what the panel shows.
            path = ::Agentmaster::ResolveClaudeDisplayTranscript(claudeId, forkParentId).path;
        }
        if (path.empty())
        {
            co_return; // no transcript yet (never prompted)
        }
        std::wstring text;
        std::wstring times; // age / last user msg / last activity, snapshotted at copy time
        // Agentmaster (the summary's conversation chain): the separator rows of the conversation the box is
        // rendered from, in display order. A rendered `\x1E<full id>` line carries only the id, so the rule
        // rewrite below takes each rule's label ("fork <id>" after a fork's parent) from its row. Stays empty
        // for Codex: a rollout has no chain, hence no separator.
        std::vector<SummaryRow> separatorRows;
        if (codex)
        {
            const auto info = ::Agentmaster::ReadCodexRolloutInfo(path, 0 /* whole file */, 200 /* prompts */);
            times = FormatTimesLine(info.createdUnixMs, 0 /* no last-user ts in a rollout */, info.lastActivityUnixMs);
            text = RenderCodexSummary(info, id, cwd, path, resumeCmd, glyph, label, /*full*/ true, wrapNewlines, truncate, ::Agentmaster::kSummaryListOrder); // newest first, like the panel
        }
        else
        {
            auto a = ::Agentmaster::AnalyzeSessionTranscript(path, 0 /* whole file */);
            // The whole conversation: every earlier session this one continues (CollectConversationUpstream —
            // cached engine-side, so a copy right after the panel loaded costs nothing extra), numbered as one
            // with the session's own parts. The COMPLETE copyable box always carries it.
            const auto upstream = ::Agentmaster::CollectConversationUpstream(std::filesystem::path{ path }, MakeRecordedPredecessorLookup(registry));
            const auto conversation = ::Agentmaster::BuildSummaryConversation(a, upstream, /*showHistory*/ true, [&registry](const std::wstring& sid) {
                return SummarySessionTitleOf(registry, sid);
            });
            // Keep the separators for the rule rewrite below: `conversation` ends with this block, and the
            // rewrite runs after the times line is prepended. Kept in TIME order (the conversation's own); the
            // rewrite walks them in the order the box drew them (kSummaryListOrder), the way the panel does.
            for (const auto& row : conversation)
            {
                if (!row.sessionId.empty())
                {
                    separatorRows.push_back(row);
                }
            }
            // Agentmaster (subagent activity): fold the newest subagent side-file write into "last
            // activity" so a copy taken WHILE a Task/Agent subagent runs matches the live panel — the
            // parent transcript's a.lastTs stays quiescent then (the same fold ReadTranscriptLastActivityTail
            // does for the observer's convLastActivityUnixMs). max() only ever makes it fresher.
            int64_t copyLastActMs = IsoToUnixMs(a.lastTs);
            if (const int64_t subMs = ::Agentmaster::SubagentActivityUnixMs(path); subMs > copyLastActMs)
            {
                copyLastActMs = subMs;
            }
            times = FormatTimesLine(IsoToUnixMs(a.firstTs), IsoToUnixMs(a.lastUserTs), copyLastActMs);
            std::wstring planFile = a.planFilePath;
            if (planFile.empty() && a.hasPlanContent && !a.parentSessionId.empty())
            {
                const std::wstring parentPath = ::Agentmaster::ResolveClaudeTranscriptPath(a.parentSessionId);
                if (!parentPath.empty())
                {
                    planFile = ::Agentmaster::FindPlanFileInTranscript(parentPath);
                }
            }
            text = RenderSummaryBox(a, id, cwd, path, resumeCmd, glyph, label, planFile, /*full*/ true, wrapNewlines, truncate, conversation, ::Agentmaster::kSummaryListOrder); // the COMPLETE copyable box always carries the whole conversation, newest first like the panel
        }
        if (text.empty() || !disp)
        {
            co_return;
        }
        if (!times.empty())
        {
            text = times + L"\n" + text; // the times line leads the copied box (the display shows it live)
        }
        // The clipboard gets PLAIN text, so turn each separator sentinel into a visible ─ rule (the
        // display path turns the same sentinel into a Border instead).
        for (size_t p = text.find(kSepMark); p != std::wstring::npos; p = text.find(kSepMark, p))
        {
            text.replace(p, 1, std::wstring(48, L'\x2500')); // ──────────────────────────────────────────────── (48)
        }
        // ...and each SESSION separator (`\x1E<full id>`, the end of an earlier session's part) into a plain
        // rule that keeps the FULL id — in a pasted summary the id is the useful part (`claude --resume <id>`
        // reopens that earlier session; a fork's parent may have gone on past the fork since), so it is never
        // shortened here. Like the panel's rule, a fork's parent reads "fork <id>".
        // The row each line was rendered from is found the way the panel finds it (_SetSummaryContent's
        // separator cursor): RenderSummaryBox wrote one `\x1E` line per separator row, in the order it drew the
        // rows (kSummaryListOrder — newest first, so the LAST separator row's line comes first), so a line
        // belongs to the NEXT row in that order, and only when that row carries the line's id. `sepLinesSeen`
        // counts the separator lines matched so far, from the top; SummaryDisplayIndex turns it into the index
        // of the row the next line must carry (the rows are kept in time order).
        size_t sepLinesSeen = 0;
        for (size_t p = text.find(kSessionSepMark); p != std::wstring::npos; p = text.find(kSessionSepMark, p))
        {
            const size_t eol = text.find(L'\n', p);
            const size_t idEnd = (eol == std::wstring::npos) ? text.size() : eol;
            const std::wstring sid = text.substr(p + 1, idEnd - (p + 1));
            // A line no row matches keeps the bare id (the rule's form before the "fork" label); the cursor
            // then stays, so a later line still meets its own row.
            std::wstring name = sid;
            if (sepLinesSeen < separatorRows.size())
            {
                const SummaryRow& expected = separatorRows[::Agentmaster::SummaryDisplayIndex(sepLinesSeen, separatorRows.size(), ::Agentmaster::kSummaryListOrder)];
                if (expected.sessionId == sid)
                {
                    name = ::Agentmaster::SummarySeparatorLabel(expected, 0); // 0 = the whole id
                    ++sepLinesSeen;
                }
            }
            const std::wstring rule = std::wstring(4, L'\x2500') + L" " + name + L" " + std::wstring(4, L'\x2500'); // ──── <id> ──── or ──── fork <id> ────
            text.replace(p, idEnd - p, rule);
            p += rule.size(); // resume after the replacement (the rule itself holds no sentinel)
        }
        // ...and each COMPACTION line (`\x1D<label>`, where a /compact cut the conversation) into a plain rule
        // with its label, drawn like a session separator's so a pasted summary reads the same way the panel
        // does: "──── compacted · auto · 923k→27k ────". The line carries its whole label, so no row is needed.
        for (size_t p = text.find(kCompactionMark); p != std::wstring::npos; p = text.find(kCompactionMark, p))
        {
            const size_t eol = text.find(L'\n', p);
            const size_t labelEnd = (eol == std::wstring::npos) ? text.size() : eol;
            const std::wstring name = text.substr(p + 1, labelEnd - (p + 1));
            const std::wstring rule = std::wstring(4, L'\x2500') + L" " + name + L" " + std::wstring(4, L'\x2500'); // ──── compacted · … ────
            text.replace(p, labelEnd - p, rule);
            p += rule.size(); // resume after the replacement (the rule itself holds no sentinel)
        }
        disp.TryEnqueue([text]() { CopyTextToClipboard(text); });
        }
        catch (...)
        {
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[summary] contained CopySummaryAsync throw (no crash)\n");
        }
    }
}
