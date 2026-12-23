<#
.SYNOPSIS
    Plays an assistive UI Automation client: subscribes to the Agentmaster window's structure-changed and property-changed
    events (the whole subtree) and to focus changes, counts what arrives, and stays subscribed for -Seconds - to measure
    what such a client (a screen reader, a clipboard or AI tool that watches apps) adds to the transcript overlay's build.

.DESCRIPTION
    XAML raises an automation event only when some client listens for it (AutomationPeer::ListenerExists), so the same
    build costs more on a PC that runs such a client. Run this in the background, then run run.ps1; compare with a run
    without it. Writes the event counts to -OutFile when it ends.

    The handlers are C# (Add-Type): UI Automation delivers events on its own threads, where a PowerShell script block has
    no runspace to run in.

.PARAMETER Seconds
    How long to stay subscribed.
.PARAMETER OutFile
    Where the counts go ("structure=N property=N focus=N").
.OUTPUTS
    Nothing; throws when no Agentmaster window exists.
#>
param(
    [int]$Seconds = 600,
    [string]$OutFile = 'C:\perf\out\uia-listener.txt'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type -ReferencedAssemblies UIAutomationClient, UIAutomationTypes, WindowsBase -TypeDefinition @"
using System;
using System.Threading;
using System.Windows.Automation;
/// <summary>Counts the automation events a window raises while subscribed (thread-safe: UIA calls from its own threads).</summary>
public static class AmUiaListener {
    static int structure, property, focus;
    static StructureChangedEventHandler onStructure = (s, e) => Interlocked.Increment(ref structure);
    static AutomationPropertyChangedEventHandler onProperty = (s, e) => Interlocked.Increment(ref property);
    static AutomationFocusChangedEventHandler onFocus = (s, e) => Interlocked.Increment(ref focus);
    /// <summary>Subscribes to the window's subtree (structure, Name / BoundingRectangle changes) and to focus changes.</summary>
    public static void Subscribe(IntPtr hwnd) {
        var win = AutomationElement.FromHandle(hwnd);
        Automation.AddStructureChangedEventHandler(win, TreeScope.Subtree, onStructure);
        Automation.AddAutomationPropertyChangedEventHandler(win, TreeScope.Subtree, onProperty,
            AutomationElement.NameProperty, AutomationElement.BoundingRectangleProperty);
        Automation.AddAutomationFocusChangedEventHandler(onFocus);
    }
    /// <summary>Removes every handler and returns the counts.</summary>
    public static string Stop() {
        Automation.RemoveAllEventHandlers();
        return "structure=" + structure + " property=" + property + " focus=" + focus;
    }
}
"@
$proc = Get-Process Agentmaster | Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } | Select-Object -First 1
if (-not $proc) { throw 'no Agentmaster window' }
[AmUiaListener]::Subscribe($proc.MainWindowHandle)
Start-Sleep -Seconds $Seconds
[IO.File]::WriteAllText($OutFile, [AmUiaListener]::Stop())
