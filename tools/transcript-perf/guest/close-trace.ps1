<#
.SYNOPSIS
    Records a WPR CPU trace around ONE close of the transcript overlay (a click on its backdrop), to see what the close's
    UI-thread freeze is spent on. Run it while a big view is open and built (after run.ps1 ended with "done").

.DESCRIPTION
    Starts `wpr -start CPU -filemode`, clicks the backdrop outside the card (the overlay closes as a user closes it), pings
    the window (WM_NULL) until it answers within 100 ms again, waits one more second, stops the trace into
    <OutDir>\<Label>.etl (compressed) and copies it to Z:\perf\etl. Writes <OutDir>\<Label>.txt with the freeze's length and
    the longest key wait, and removes C:\perf\overlay-open.flag (the overlay is closed now).

.PARAMETER Label
    The output files' name.
.PARAMETER OutDir
    Where the trace and the result go.
.PARAMETER BackdropX
    Screen x of a backdrop point outside the card (1900 for a maximized 1920 x 1032 window).
.PARAMETER BackdropY
    Screen y of that point (1015).
.OUTPUTS
    Nothing; throws when no Agentmaster window exists.
#>
param(
    [string]$Label = 'close-trace',
    [string]$OutDir = 'C:\perf\out',
    [int]$BackdropX = 1900,
    [int]$BackdropY = 1015
)
$ErrorActionPreference = 'Stop'
if (-not ('AmCloseProbe' -as [type])) {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
/// <summary>A real click and a WM_NULL round trip: what the close probe needs.</summary>
public static class AmCloseProbe {
    [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] static extern void mouse_event(uint flags, uint dx, uint dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] static extern IntPtr SendMessageTimeoutW(IntPtr hwnd, uint msg, UIntPtr w, IntPtr l, uint flags, uint timeoutMs, out UIntPtr result);
    /// <summary>Moves the pointer to (x, y) and presses and releases the left button there.</summary>
    public static void Click(int x, int y) {
        SetCursorPos(x, y);
        mouse_event(0x0002, 0, 0, 0, UIntPtr.Zero);
        mouse_event(0x0004, 0, 0, 0, UIntPtr.Zero);
    }
    /// <summary>One WM_NULL round trip to the window's thread in ms (blocks up to timeoutMs); -1 on a timeout.</summary>
    public static double PingMs(IntPtr hwnd, uint timeoutMs) {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        UIntPtr result;
        IntPtr ok = SendMessageTimeoutW(hwnd, 0, UIntPtr.Zero, IntPtr.Zero, 0, timeoutMs, out result);
        return ok == IntPtr.Zero ? -1 : sw.Elapsed.TotalMilliseconds;
    }
}
"@
}
$proc = Get-Process Agentmaster | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
if (-not $proc) { throw 'no Agentmaster window' }
$hwnd = $proc.MainWindowHandle
$etl = Join-Path $OutDir "$Label.etl"
$memBefore = $proc.PrivateMemorySize64

$ErrorActionPreference = 'Continue' # native stderr under 2>&1 is an error record in PowerShell 5.1
& wpr.exe -cancel 2>&1 | Out-Null
& wpr.exe -start CPU -filemode 2>&1 | Out-Null
$ErrorActionPreference = 'Stop'
Start-Sleep -Seconds 2

$sw = [Diagnostics.Stopwatch]::StartNew()
[AmCloseProbe]::Click($BackdropX, $BackdropY)
Start-Sleep -Milliseconds 50
$longest = 0.0
$pings = 0
while ($sw.Elapsed.TotalSeconds -lt 300) {
    $ping = [AmCloseProbe]::PingMs($hwnd, 120000)
    $pings++
    if ($ping -gt $longest) { $longest = $ping }
    if ($pings -gt 3 -and $ping -ge 0 -and $ping -lt 100) { break }
    Start-Sleep -Milliseconds 50
}
$freezeMs = $sw.Elapsed.TotalMilliseconds
Start-Sleep -Seconds 1

$ErrorActionPreference = 'Continue'
& wpr.exe -stop $etl -compress -skipPdbGen 2>&1 | Out-Null
$ErrorActionPreference = 'Stop'
Remove-Item -Force -ErrorAction SilentlyContinue 'C:\perf\overlay-open.flag'
$proc.Refresh()
$text = 'close     {0:F0} ms until answering again, longest key wait {1:F0} ms; private {2:N0} MB -> {3:N0} MB' -f $freezeMs, $longest, ($memBefore / 1MB), ($proc.PrivateMemorySize64 / 1MB)
[IO.File]::WriteAllText((Join-Path $OutDir "$Label.txt"), $text)
New-Item -ItemType Directory -Force 'Z:\perf\etl' | Out-Null
Copy-Item $etl 'Z:\perf\etl\' -Force
