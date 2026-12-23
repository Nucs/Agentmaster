<#
.SYNOPSIS
    Times ONE open of Agentmaster's transcript overlay (Show Transcript) on one session, in a claude-fleet test desktop:
    from the click on the session's closed card in the side panel to the overlay's "... rendered in X" status (every
    block built), optionally inside a WPR CPU trace for the hotspot analysis.

.DESCRIPTION
    The overlay opens at the tab settings.json remembers (`settings.transcriptOverlayLevel`, read fresh from disk at every
    open: TRANSCRIPT_OVERLAY.md 3a), so the script writes -Level there first and then clicks the card - a never-opened
    session's card opens its transcript at once (SIDE_PANEL.md 2r).

    The overlay's status text (the TextBlock right of the tabs) is searched for only right after the click, while the
    overlay is up and its body still empty (the tabs come first in the tree), then only its Name is read every ~20 ms: a
    descendant search over a built transcript - or one that finds nothing, which walks the whole tree - is XAML's quadratic
    sibling walk on the app's UI thread (UI_THREAD.md 16) and distorts the very thing measured; one started while a big view
    closed crawled for 10+ minutes. (A UI Automation hit test does not reach into the XAML island: FromPoint answers the
    top-level window.) The cards' spots are searched for once and cached in C:\perf\cards.json; whether the last run left
    the overlay open is a file (C:\perf\overlay-open.flag); an open overlay is closed by a click on its backdrop
    (-BackdropX/-BackdropY), and that close is measured with WM_NULL pings (how long a key press would have waited).

    Phases recorded (milliseconds from the click):
      overlay   - the status element first answers (the card is on screen)
      render    - the first "Laying out ..." (the off-thread render landed; the UI build starts)
      done      - the first "... rendered in ..." (every block built)
    plus every distinct status text with its time (the build's progress), the UI thread's CPU time over the run, the
    process's CPU time, working set and private bytes after it, and the hooks.log lines the run wrote.

    Footgun: the script clicks REAL screen coordinates (SendInput-level mouse events), so nothing else may drive the
    desktop's pointer during a run, and the Agentmaster window must not be covered at the card.

.PARAMETER Key
    The session's 8-character key: the card's automation id is am.side.card.<Key>.
.PARAMETER Level
    The settings name of the tab to open at: default, max, full, compact, minimal, custom, user-only, assistant-only, diff.
.PARAMETER Label
    The run's name: the output files are <OutDir>\<Label>.txt (and .etl with -Etw).
.PARAMETER Etw
    Wrap the run in `wpr -start CPU -filemode` / `wpr -stop <Label>.etl` (sampled CPU with stacks, context switches).
.PARAMETER TimeoutSec
    Give up after this many seconds without the done status (the result says "timeout").
.PARAMETER ProfileDir
    The Agentmaster profile the instance runs on (its settings.json and hooks.log).
.PARAMETER OutDir
    Where the results go; created when missing.
.PARAMETER BackdropX
    Screen x of a point on the overlay's backdrop outside its card, where a click closes the overlay and the pointer rests
    between runs (1900 for that window).
.PARAMETER BackdropY
    Screen y of that point (1015 for that window).
.OUTPUTS
    Writes <OutDir>\<Label>.txt and finally <OutDir>\<Label>.done (the poller's signal); returns nothing.
    Throws (terminating, before any click) when the Agentmaster window or the card cannot be found; every later failure is
    written into the result file instead, so the .done signal always comes.
#>
param(
    [Parameter(Mandatory = $true)] [string]$Key,
    [string]$Level = 'diff',
    [Parameter(Mandatory = $true)] [string]$Label,
    [switch]$Etw,
    [int]$TimeoutSec = 1200,
    [string]$ProfileDir = 'C:\amprof',
    [string]$OutDir = 'C:\perf\out',
    [int]$BackdropX = 1900,
    [int]$BackdropY = 1015
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$resultPath = Join-Path $OutDir "$Label.txt"
$donePath = Join-Path $OutDir "$Label.done"
Remove-Item -Force -ErrorAction SilentlyContinue $resultPath, $donePath
# A run started hidden has nobody to show a failure to: any terminating error writes itself into the result file and
# raises the .done signal with "error", so the poller never waits for a run that died.
trap {
    [IO.File]::WriteAllText($resultPath, "error: $($_.Exception.Message)`r`n$($_.InvocationInfo.PositionMessage)")
    [IO.File]::WriteAllText($donePath, 'error')
    break
}

Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
if (-not ('AmPerfInput' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
/// <summary>The few Win32 calls the timing driver needs: a real click, a real key, a thread's CPU time.</summary>
public static class AmPerfInput {
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint tid);
    [DllImport("kernel32.dll")] static extern bool GetThreadTimes(IntPtr h, out long created, out long exited, out long kernel, out long user);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, UIntPtr w, IntPtr l, uint flags, uint timeoutMs, out UIntPtr result);
    /// <summary>
    /// One WM_NULL round trip to the window's thread: how long a message (a key press) waits for the UI thread now, in
    /// ms. Blocks up to timeoutMs; returns -1 when the call timed out or failed.
    /// </summary>
    public static double PingMs(IntPtr hwnd, uint timeoutMs) {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        UIntPtr result;
        IntPtr ok = SendMessageTimeoutW(hwnd, 0 /* WM_NULL */, UIntPtr.Zero, IntPtr.Zero, 0 /* SMTO_NORMAL */, timeoutMs, out result);
        return ok == IntPtr.Zero ? -1 : sw.Elapsed.TotalMilliseconds;
    }
    /// <summary>Moves the pointer to (x, y) and presses and releases the left button there.</summary>
    public static void Click(int x, int y) {
        SetCursorPos(x, y);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero); // LEFTDOWN
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero); // LEFTUP
    }
    /// <summary>Moves the pointer to (x, y) without pressing anything.</summary>
    public static void MoveTo(int x, int y) { SetCursorPos(x, y); }
    /// <summary>Presses and releases one virtual key (to the foreground window).</summary>
    public static void Key(byte vk) {
        keybd_event(vk, 0, 0, UIntPtr.Zero);
        keybd_event(vk, 0, 2, UIntPtr.Zero); // KEYEVENTF_KEYUP
    }
    /// <summary>The thread's kernel + user CPU time in ms, or -1 when it cannot be opened.</summary>
    public static double ThreadCpuMs(uint tid) {
        IntPtr h = OpenThread(0x0800, false, tid); // THREAD_QUERY_LIMITED_INFORMATION
        if (h == IntPtr.Zero) return -1;
        long c, e, k, u;
        bool ok = GetThreadTimes(h, out c, out e, out k, out u);
        CloseHandle(h);
        return ok ? (k + u) / 10000.0 : -1;
    }
}
"@
}

$lines = New-Object System.Collections.Generic.List[string]

function Note {
    <#
    .SYNOPSIS
        Adds one line to the run's result (written to <Label>.txt at the end, in order).
    .PARAMETER text
        The line.
    .OUTPUTS
        Nothing; never throws.
    #>
    param([string]$text)
    $lines.Add($text)
}

# --- the window and the card (a failure here throws: nothing was clicked) ---------------------------------------------
$proc = Get-Process Agentmaster -ErrorAction Stop | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
if (-not $proc) { throw 'no Agentmaster window' }
$hwnd = $proc.MainWindowHandle
[uint32]$ownerPid = 0
$uiTid = [AmPerfInput]::GetWindowThreadProcessId($hwnd, [ref]$ownerPid)
$win = [Windows.Automation.AutomationElement]::FromHandle($hwnd)
$scope = [Windows.Automation.TreeScope]::Descendants
$idProp = [Windows.Automation.AutomationElement]::AutomationIdProperty
$nameProp = [Windows.Automation.AutomationElement]::NameProperty
$diffTabCond = New-Object Windows.Automation.PropertyCondition($nameProp, 'Diff transcript')
$statusPattern = '^(Rendering|Laying out|.* rendered in )'
# Whether the last run left the overlay open (a run ends with its view built and on screen): a file, never a UI Automation
# search - a descendant search finds nothing only after walking the whole tree, and one started while a big view closed
# crawled for 10+ minutes (XAML's quadratic sibling walk, UI_THREAD.md 16).
$openFlag = 'C:\perf\overlay-open.flag'

function Get-StatusElement {
    <#
    .SYNOPSIS
        Finds the overlay's status text: the first Text element after the Diff tab among its siblings (the tabs row).
    .DESCRIPTION
        Footgun: call it only while the overlay is OPEN and its body still empty (right after the click): the tabs come first in
        the tree then, so the search stops early. With no overlay up it walks the whole window (XAML's quadratic sibling
        walk, UI_THREAD.md 16) before answering nothing.
    .OUTPUTS
        The status element, or $null when the overlay is not up yet (or the Diff tab has no Text sibling within six steps).
        UI Automation failures (the element gone mid-walk) propagate as exceptions to the caller's try.
    #>
    $tab = $win.FindFirst($scope, $diffTabCond)
    if (-not $tab) { return $null }
    $walker = [Windows.Automation.TreeWalker]::ControlViewWalker
    $next = $walker.GetNextSibling($tab)
    for ($i = 0; $next -and $i -lt 6; $i++) {
        if ($next.Current.ControlType -eq [Windows.Automation.ControlType]::Text) { return $next }
        $next = $walker.GetNextSibling($next)
    }
    return $null
}

# An overlay left open by an earlier run is closed the way a user closes it - a click on the backdrop outside the card - and
# the close itself is measured: its teardown runs on the UI thread, so WM_NULL pings tell how long the window could not take
# a key press (the longest ping), then how long until the UI thread is idle (a second under 50 ms of CPU, at most 120 s), and
# the memory before and after.
[void][AmPerfInput]::SetForegroundWindow($hwnd)
$proc.Refresh()
if (Test-Path $openFlag) {
    Remove-Item -Force $openFlag
    $memBeforeClose = '{0:N0} MB private, ws {1:N0} MB' -f ($proc.PrivateMemorySize64 / 1MB), ($proc.WorkingSet64 / 1MB)
    $closeSw = [Diagnostics.Stopwatch]::StartNew()
    $closeCpu0 = [AmPerfInput]::ThreadCpuMs($uiTid)
    [AmPerfInput]::Click($BackdropX, $BackdropY)
    Start-Sleep -Milliseconds 50
    $longestPing = 0.0
    $pings = 0
    while ($closeSw.Elapsed.TotalSeconds -lt 300) {
        $ping = [AmPerfInput]::PingMs($hwnd, 120000)
        $pings++
        if ($ping -gt $longestPing) { $longestPing = $ping }
        # Answering again: a quick ping after the click was handled (the first pings may come before the click's own work).
        if ($pings -gt 3 -and $ping -ge 0 -and $ping -lt 100) { break }
        Start-Sleep -Milliseconds 50
    }
    $closeGoneMs = $closeSw.Elapsed.TotalMilliseconds
    $settleSw = [Diagnostics.Stopwatch]::StartNew()
    while ($settleSw.Elapsed.TotalSeconds -lt 120) {
        $c0 = [AmPerfInput]::ThreadCpuMs($uiTid)
        Start-Sleep -Milliseconds 1000
        if (([AmPerfInput]::ThreadCpuMs($uiTid) - $c0) -lt 50) { break }
    }
    $closeCpuMs = [AmPerfInput]::ThreadCpuMs($uiTid) - $closeCpu0
    $proc.Refresh()
    Note ('close     {0:F0} ms until gone and answering (longest key wait {1:F0} ms), idle after {2:F1} s more; UI-thread CPU {3:F0} ms; memory {4} -> {5:N0} MB private, ws {6:N0} MB' -f $closeGoneMs, $longestPing, $settleSw.Elapsed.TotalSeconds, $closeCpuMs, $memBeforeClose, ($proc.PrivateMemorySize64 / 1MB), ($proc.WorkingSet64 / 1MB))
}
else {
    Note ('before    memory {0:N0} MB private, ws {1:N0} MB (no overlay was open)' -f ($proc.PrivateMemorySize64 / 1MB), ($proc.WorkingSet64 / 1MB))
}

# The card's spot: from the cache (the closed cards do not move), else ONE search while no overlay is open (small tree).
$cardsPath = 'C:\perf\cards.json'
$cards = @{}
if (Test-Path $cardsPath) {
    (Get-Content $cardsPath -Raw | ConvertFrom-Json).PSObject.Properties | ForEach-Object { $cards[$_.Name] = @($_.Value[0], $_.Value[1]) }
}
if (-not $cards.ContainsKey($Key)) {
    $card = $win.FindFirst($scope, (New-Object Windows.Automation.PropertyCondition($idProp, "am.side.card.$Key")))
    if (-not $card) { throw "no card am.side.card.$Key (is the side panel's Closed list on?)" }
    $rect = $card.Current.BoundingRectangle
    $cards[$Key] = @([int]($rect.X + [Math]::Min($rect.Width / 2, 120)), [int]($rect.Y + $rect.Height / 2))
    $cards | ConvertTo-Json | Set-Content $cardsPath
}
$cx = [int]$cards[$Key][0]
$cy = [int]$cards[$Key][1]

# --- the tab to open at: the FIRST transcriptOverlayLevel in the document is the one inside "settings" -----------------
$settingsPath = Join-Path $ProfileDir 'settings.json'
$settingsText = [IO.File]::ReadAllText($settingsPath)
$levelRegex = New-Object Text.RegularExpressions.Regex('"transcriptOverlayLevel":"[^"]*"')
$settingsText = $levelRegex.Replace($settingsText, "`"transcriptOverlayLevel`":`"$Level`"", 1)
[IO.File]::WriteAllText($settingsPath, $settingsText, (New-Object Text.UTF8Encoding($false)))

$hooksPath = Join-Path $ProfileDir 'hooks.log'
$hooksStart = (Get-Item $hooksPath).Length

# Let the instance settle (the click's own work is the only work measured), then start the trace.
Start-Sleep -Seconds 3
if ($Etw) {
    # Native stderr under 2>&1 becomes error records in PowerShell 5.1, which ErrorActionPreference=Stop turns into a
    # terminating error ("wpr -cancel" with nothing recording writes one): the wpr calls run under Continue.
    $ErrorActionPreference = 'Continue'
    & wpr.exe -cancel 2>&1 | Out-Null
    $wprStart = & wpr.exe -start CPU -filemode 2>&1
    $ErrorActionPreference = 'Stop'
    Note "wpr start: $(($wprStart | ForEach-Object { "$_" }) -join ' ')"
    Start-Sleep -Seconds 2
}

$cpuUi0 = [AmPerfInput]::ThreadCpuMs($uiTid)
$proc.Refresh()
$cpuProc0 = $proc.TotalProcessorTime.TotalMilliseconds
$sw = [Diagnostics.Stopwatch]::StartNew()
$wallStart = Get-Date
[AmPerfInput]::Click($cx, $cy)
# The pointer leaves the card at once (a pointer resting on a side-panel card opens its tooltip): to the overlay's
# backdrop below the card (the card spans rows 10 %..90 % of the page), where moves and rests do nothing.
Start-Sleep -Milliseconds 30
[AmPerfInput]::MoveTo($BackdropX, $BackdropY)

# --- poll the status: found once the overlay is up (its body still empty), then only its Name is read --------------------
$status = $null
$last = $null
$tOverlay = $null; $tRender = $null; $tDone = $null; $outcome = 'timeout'
$events = New-Object System.Collections.Generic.List[string]
# The overlay takes a frame or two to appear: a search before it would walk the whole tree for nothing.
Start-Sleep -Milliseconds 250
while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
    try {
        if (-not $status) {
            $status = Get-StatusElement
            if ($status) {
                $tOverlay = $sw.Elapsed.TotalMilliseconds
                # From here on the overlay is open: the next run closes it first.
                [IO.File]::WriteAllText($openFlag, $Label)
            }
            else {
                Start-Sleep -Milliseconds 200 # not up yet: search again a little later
            }
        }
        if ($status) {
            $name = $status.Current.Name
            if ($name -ne $last) {
                $ms = $sw.Elapsed.TotalMilliseconds
                $events.Add(('{0,9:F1}  {1}' -f $ms, $name))
                $last = $name
                if (-not $tRender -and $name -like 'Laying out*') { $tRender = $ms }
                if ($name -like '* rendered in *') {
                    $tDone = $ms
                    if (-not $tRender) { $tRender = $ms }
                    $outcome = 'done'
                    break
                }
            }
        }
    }
    catch {
        $events.Add(('{0,9:F1}  [poll error] {1}' -f $sw.Elapsed.TotalMilliseconds, $_.Exception.Message))
        Start-Sleep -Milliseconds 200
    }
    Start-Sleep -Milliseconds 20
}
$cpuUi1 = [AmPerfInput]::ThreadCpuMs($uiTid)
$proc.Refresh()
$cpuProc1 = $proc.TotalProcessorTime.TotalMilliseconds

if ($Etw) {
    $etl = Join-Path $OutDir "$Label.etl"
    $sw2 = [Diagnostics.Stopwatch]::StartNew()
    $ErrorActionPreference = 'Continue' # (the same native-stderr rule as at the start)
    # Compressed (the trace leaves the desktop through the share and the link); no NGEN pdbs (nothing managed is profiled).
    $wprStop = & wpr.exe -stop $etl -compress -skipPdbGen 2>&1
    $ErrorActionPreference = 'Stop'
    Note "wpr stop: $((($wprStop | ForEach-Object { "$_" }) | Select-Object -Last 2) -join ' ') ($([int]$sw2.Elapsed.TotalSeconds) s)"
    # Out through the persist share (Z:) right away, before the next run of a batch starts.
    try {
        New-Item -ItemType Directory -Force 'Z:\perf\etl' | Out-Null
        Copy-Item $etl 'Z:\perf\etl\' -Force
        Note ('etl       {0:N0} MB copied to Z:\perf\etl' -f ((Get-Item $etl).Length / 1MB))
    }
    catch { Note "etl copy failed: $($_.Exception.Message)" }
}

# --- the result ----------------------------------------------------------------------------------------------------------
Note "label     $Label"
Note "session   $Key  level=$Level  outcome=$outcome  started=$($wallStart.ToString('HH:mm:ss.fff'))"
Note ('overlay   {0} ms' -f $tOverlay)
Note ('render    {0} ms   (click -> first "Laying out")' -f $tRender)
Note ('done      {0} ms   (click -> "rendered in")' -f $tDone)
if ($tRender -and $tDone) { Note ('build     {0:F1} ms   (first "Laying out" -> done)' -f ($tDone - $tRender)) }
Note ('ui-cpu    {0:F0} ms   (UI thread {1})' -f ($cpuUi1 - $cpuUi0), $uiTid)
Note ('proc-cpu  {0:F0} ms' -f ($cpuProc1 - $cpuProc0))
Note ('memory    ws={0:N0} MB  private={1:N0} MB  peak-ws={2:N0} MB  handles={3}' -f ($proc.WorkingSet64 / 1MB), ($proc.PrivateMemorySize64 / 1MB), ($proc.PeakWorkingSet64 / 1MB), $proc.HandleCount)
Note '--- status texts (ms from the click)'
foreach ($e in $events) { Note $e }
Note '--- hooks.log written during the run'
try {
    $fs = [IO.File]::Open($hooksPath, 'Open', 'Read', 'ReadWrite')
    [void]$fs.Seek($hooksStart, 'Begin')
    $reader = New-Object IO.StreamReader($fs, [Text.Encoding]::UTF8)
    $tail = $reader.ReadToEnd()
    $reader.Dispose()
    foreach ($l in ($tail -split "`n")) { if ($l -match '\[(transcript|ui-latency|ui-stall|exc|nav)\]') { Note $l.TrimEnd() } }
}
catch { Note "hooks.log read failed: $($_.Exception.Message)" }
[IO.File]::WriteAllLines($resultPath, $lines)
[IO.File]::WriteAllText($donePath, $outcome)
