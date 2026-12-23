<#
.SYNOPSIS
    Measures what scrolling costs in an open, fully built transcript view: real mouse-wheel steps over the view's body, each
    followed by a WM_NULL ping, and the UI thread's CPU over them.

.DESCRIPTION
    Every scroll raises the view's ViewChanged, which updates the jump buttons and (on the Diff tab) the outline's
    highlight; once the view is built, any change is a frame whose cost grows with every live element (TRANSCRIPT_PERF.md).
    Run it after run.ps1 ended with "done" (the view open and built). Moves the real pointer onto the body and back to the
    backdrop spot afterwards.

.PARAMETER Label
    The result file's name (<OutDir>\<Label>.txt).
.PARAMETER Steps
    How many wheel steps (each 120 units, one notch down).
.PARAMETER IntervalMs
    The pause between steps.
.PARAMETER BodyX
    Screen x over the view's body (right of the Diff tab's outline column).
.PARAMETER BodyY
    Screen y over the body.
.PARAMETER OutDir
    Where the result goes.
.OUTPUTS
    Nothing; writes the result file. Throws when no Agentmaster window exists.
#>
param(
    [string]$Label = 'scroll',
    [int]$Steps = 40,
    [int]$IntervalMs = 100,
    [int]$BodyX = 1000,
    [int]$BodyY = 600,
    [string]$OutDir = 'C:\perf\out'
)
$ErrorActionPreference = 'Stop'
if (-not ('AmScrollProbe' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
/// <summary>A wheel notch, a WM_NULL round trip and a thread's CPU time: what the scroll test needs.</summary>
public static class AmScrollProbe {
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, int data, UIntPtr extra);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, UIntPtr w, IntPtr l, uint flags, uint timeoutMs, out UIntPtr result);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint tid);
    [DllImport("kernel32.dll")] static extern bool GetThreadTimes(IntPtr h, out long c, out long e, out long k, out long u);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    /// <summary>Puts the pointer at (x, y).</summary>
    public static void MoveTo(int x, int y) { SetCursorPos(x, y); }
    /// <summary>One wheel notch down (-120) at the pointer.</summary>
    public static void WheelDown() { mouse_event(0x0800 /* WHEEL */, 0, 0, -120, UIntPtr.Zero); }
    /// <summary>One WM_NULL round trip in ms (blocks up to timeoutMs); -1 on a timeout.</summary>
    public static double PingMs(IntPtr hwnd, uint timeoutMs) {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        UIntPtr r;
        IntPtr ok = SendMessageTimeoutW(hwnd, 0, UIntPtr.Zero, IntPtr.Zero, 0, timeoutMs, out r);
        return ok == IntPtr.Zero ? -1 : sw.Elapsed.TotalMilliseconds;
    }
    /// <summary>The thread's kernel + user CPU in ms, or -1.</summary>
    public static double ThreadCpuMs(uint tid) {
        IntPtr h = OpenThread(0x0800, false, tid);
        if (h == IntPtr.Zero) return -1;
        long c, e, k, u;
        bool ok = GetThreadTimes(h, out c, out e, out k, out u);
        CloseHandle(h);
        return ok ? (k + u) / 10000.0 : -1;
    }
}
"@
}
$proc = Get-Process Agentmaster | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
if (-not $proc) { throw 'no Agentmaster window' }
$hwnd = $proc.MainWindowHandle
[uint32]$ownerPid = 0
$uiTid = [AmScrollProbe]::GetWindowThreadProcessId($hwnd, [ref]$ownerPid)
[AmScrollProbe]::MoveTo($BodyX, $BodyY)
Start-Sleep -Milliseconds 500
$pings = New-Object System.Collections.Generic.List[double]
$cpu0 = [AmScrollProbe]::ThreadCpuMs($uiTid)
$sw = [Diagnostics.Stopwatch]::StartNew()
for ($i = 0; $i -lt $Steps; $i++) {
    [AmScrollProbe]::WheelDown()
    $pings.Add([AmScrollProbe]::PingMs($hwnd, 60000))
    Start-Sleep -Milliseconds $IntervalMs
}
$wall = $sw.Elapsed.TotalMilliseconds
$cpu = [AmScrollProbe]::ThreadCpuMs($uiTid) - $cpu0
[AmScrollProbe]::MoveTo(1900, 1015)
$sorted = $pings | Sort-Object
$text = 'scroll    {0} wheel steps in {1:F0} ms: UI-thread CPU {2:F0} ms ({3:F1} ms per step); ping after a step: median {4:F0} ms, max {5:F0} ms' -f $Steps, $wall, $cpu, ($cpu / $Steps), $sorted[[int]($sorted.Count / 2)], $sorted[-1]
[IO.File]::WriteAllText((Join-Path $OutDir "$Label.txt"), $text)
