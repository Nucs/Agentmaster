<#
.SYNOPSIS
    Clicks one spot of the open transcript overlay (a header button: the line-wrap toggle, full screen) and measures the
    freeze it causes: how long until the window answers a WM_NULL within 100 ms again, the longest wait, and the UI
    thread's CPU until it is idle (a second under 50 ms of CPU).

.DESCRIPTION
    A whole-view change - the wrap toggle re-measures every text block of every built view, full screen re-lays the card
    out - costs O(everything built). Run it with a big view open and built; it clicks the REAL screen at (X, Y), then puts
    the pointer back on the backdrop spot.

.PARAMETER Label
    The result file's name (<OutDir>\<Label>.txt).
.PARAMETER X
    Screen x of the button (the wrap toggle of a maximized 1920 x 1032 window: 1662).
.PARAMETER Y
    Screen y of the button (154).
.PARAMETER OutDir
    Where the result goes.
.OUTPUTS
    Nothing; writes the result file. Throws when no Agentmaster window exists.
#>
param(
    [string]$Label = 'click-freeze',
    [int]$X = 1662,
    [int]$Y = 154,
    [string]$OutDir = 'C:\perf\out'
)
$ErrorActionPreference = 'Stop'
if (-not ('AmClickFreeze' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
/// <summary>A real click, a WM_NULL round trip and a thread's CPU time: what the freeze test needs.</summary>
public static class AmClickFreeze {
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, UIntPtr w, IntPtr l, uint flags, uint timeoutMs, out UIntPtr result);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("kernel32.dll")] static extern IntPtr OpenThread(uint access, bool inherit, uint tid);
    [DllImport("kernel32.dll")] static extern bool GetThreadTimes(IntPtr h, out long c, out long e, out long k, out long u);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr h);
    /// <summary>Moves the pointer to (x, y) and presses and releases the left button there.</summary>
    public static void Click(int x, int y) {
        SetCursorPos(x, y);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    /// <summary>Puts the pointer at (x, y).</summary>
    public static void MoveTo(int x, int y) { SetCursorPos(x, y); }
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
$uiTid = [AmClickFreeze]::GetWindowThreadProcessId($hwnd, [ref]$ownerPid)
$cpu0 = [AmClickFreeze]::ThreadCpuMs($uiTid)
$sw = [Diagnostics.Stopwatch]::StartNew()
[AmClickFreeze]::Click($X, $Y)
Start-Sleep -Milliseconds 30
[AmClickFreeze]::MoveTo(1900, 1015)
$longest = 0.0
$pings = 0
while ($sw.Elapsed.TotalSeconds -lt 600) {
    $ping = [AmClickFreeze]::PingMs($hwnd, 300000)
    $pings++
    if ($ping -gt $longest) { $longest = $ping }
    if ($pings -gt 3 -and $ping -ge 0 -and $ping -lt 100) { break }
    Start-Sleep -Milliseconds 50
}
$answering = $sw.Elapsed.TotalMilliseconds
$settle = [Diagnostics.Stopwatch]::StartNew()
while ($settle.Elapsed.TotalSeconds -lt 300) {
    $c = [AmClickFreeze]::ThreadCpuMs($uiTid)
    Start-Sleep -Milliseconds 1000
    if (([AmClickFreeze]::ThreadCpuMs($uiTid) - $c) -lt 50) { break }
}
$cpu = [AmClickFreeze]::ThreadCpuMs($uiTid) - $cpu0
$text = 'click     at ({0},{1}): answering after {2:F0} ms (longest key wait {3:F0} ms), idle after {4:F1} s more; UI-thread CPU {5:F0} ms' -f $X, $Y, $answering, $longest, $settle.Elapsed.TotalSeconds, $cpu
[IO.File]::WriteAllText((Join-Path $OutDir "$Label.txt"), $text)
