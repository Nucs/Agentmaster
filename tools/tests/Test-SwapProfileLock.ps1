# SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
# SPDX-License-Identifier: AGPL-3.0-or-later

#Requires -Version 7
<#
.SYNOPSIS
    Tests of the PROFILE LOCK in tools\Swap-AgentmasterLayout.ps1: the part of a swap that keeps a launch of
    Agentmaster out while the swap runs (2026-12-03: a taskbar click during a production swap started the OLD version
    again, the register was refused for two minutes, and the swap rolled back).

.DESCRIPTION
    Plain PowerShell 7, the swap's own runtime (no Pester). It never stops, registers or launches anything real, and
    reads no profile of this PC. The swap script is PARSED, never run: the functions under test are defined here from
    their source text, and every check calls them on scratch folders under %TEMP%, on test-only mutex names, and on
    stand-in process records. For the closing checks, Stop-Process itself is replaced by a recorder. What it pins:
      * the swap script parses and defines every function this test exercises;
      * the lock's names are the app's: the literal that the m5 harness pins for C:\Users\x\.agentmaster
        (tests_spawn_sched.cpp, ProfileMutexNamesFor), one name for two spellings of a folder, separate names for the
        release and dev profiles, and only A-Z folded, as in the app;
      * the profile that a launch opens, in the app's order: the saved AGENTMASTER_PROFILE, the exe-side pointer
        (absolute, relative, comments and blank lines), the portable marker, the home map (the family's LAST line wins,
        past a BOM; another family's line and a key in another case do not count), the identity's default;
      * the lock as the app's guard sees it, on the real kernel: while the swap holds a name, CreateMutexW on it
        answers ERROR_ALREADY_EXISTS, which is what turns a launch away. Once released the name is free again, and a
        second release is harmless;
      * which processes count as launches made during the swap, and what happens to them: closed while the lock is
        held; the end of the swap (a throw, never a stop) when no lock is held; left alone after the register
        (-WhenLockedOnly);
      * the register retry's description of what is left under the old folder.

.OUTPUTS
    One line per failed check, then a summary; the exit code is the number of failed checks.

.EXAMPLE
    pwsh -NoProfile -File tools\tests\Test-SwapProfileLock.ps1
#>

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$swap = Join-Path $repo 'tools\Swap-AgentmasterLayout.ps1'

$script:checks = 0
$script:failures = 0

<#
.SYNOPSIS
    Record one check: count it, and print it when it fails.
.PARAMETER Condition
    The checked condition.
.PARAMETER Message
    What it proves.
#>
function Assert {
    param([bool]$Condition, [string]$Message)
    $script:checks++
    if (-not $Condition) {
        $script:failures++
        Write-Host "  [FAIL] $Message" -ForegroundColor Red
    }
}

Write-Host 'Swap-AgentmasterLayout.ps1, the profile lock:'

# ---- the script, and the functions under test ---------------------------------------------------------
$tokens = $null
$errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($swap, [ref]$tokens, [ref]$errors)
Assert ($errors.Count -eq 0) "parse: Swap-AgentmasterLayout.ps1 parses ($($errors.Count) error(s))"
$definitions = @{}
foreach ($fn in $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)) {
    $definitions[$fn.Name] = $fn.Extent.Text
}
# Write-Step is checked for but not loaded: the recorder below stands in for it, so the checks can read what the swap
# would print, and a test run prints only its own lines.
$underTest = @(
    'Get-ProcessUnder', 'Get-ProcessUnderOrNull', 'Get-SavedProfileVariable', 'Resolve-LaunchProfileDir',
    'Get-ProfileLockNames', 'Get-ProfileLockNameState', 'Enter-ProfileLock', 'Exit-ProfileLock',
    'Get-LaunchDuringSwap', 'Close-LaunchDuringSwap', 'Format-ProcessesLeft'
)
Assert ($definitions.ContainsKey('Write-Step')) 'functions: the swap script defines Write-Step'
foreach ($name in $underTest) {
    Assert ($definitions.ContainsKey($name)) "functions: the swap script defines $name"
    # Dot-sourced, so each function lands in THIS script's scope, where the state below ($script:profileLocks, $result,
    # $guiNames, ...) lives, as it lives in the swap script's own scope there.
    if ($definitions.ContainsKey($name)) { . ([scriptblock]::Create($definitions[$name])) }
}

$script:steps = [System.Collections.Generic.List[string]]::new()
<#
.SYNOPSIS
    Stands in for the swap's Write-Step: keeps each line for the checks instead of printing it.
.PARAMETER Message
    The line.
#>
function Write-Step([string]$Message) { $script:steps.Add($Message) }

# The real kernel, as the app's guard calls it (ProfileBootstrap.h, TakeProfileMutexName).
Add-Type -Namespace AmSwapLockTest -Name Kernel -MemberDefinition @'
[DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
public static extern System.IntPtr CreateMutexW(System.IntPtr attributes, bool initialOwner, string name);
[DllImport("kernel32.dll", SetLastError = true)]
public static extern bool CloseHandle(System.IntPtr handle);
'@

<#
.SYNOPSIS
    What the app's guard reads for a mutex name: CreateMutexW, initially owned, then the last error; the handle is closed
    again at once, as the guard closes the handle of a mutex that already existed.
.PARAMETER Name
    The mutex name.
.OUTPUTS
    [string] 'held elsewhere' (ERROR_ALREADY_EXISTS: a launch would exit), 'acquired' (the name was free), or
    'failed (<error>)'.
#>
function Get-GuardVerdict([string]$Name) {
    $handle = [AmSwapLockTest.Kernel]::CreateMutexW([IntPtr]::Zero, $true, $Name)
    $lastError = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    if ($handle -eq [IntPtr]::Zero) { return "failed ($lastError)" }
    [void][AmSwapLockTest.Kernel]::CloseHandle($handle)
    if ($lastError -eq 183) { return 'held elsewhere' }   # ERROR_ALREADY_EXISTS
    return 'acquired'
}

# The swap script's state, which the functions under test read and write.
$script:profileLocks = [System.Collections.Generic.List[System.Threading.Mutex]]::new()
$script:closedPids = [System.Collections.Generic.HashSet[int]]::new()
$PackageName = 'Agentmaster'
$result = [pscustomobject]@{ LaunchesClosed = @() }

$scratch = Join-Path ([IO.Path]::GetTempPath()) ('am-swaplock-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $scratch | Out-Null
try {
    # ---- the names ------------------------------------------------------------------------------------------
    $names = @(Get-ProfileLockNames 'C:\Users\x\.agentmaster')
    Assert ($names.Count -eq 2 -and $names[0] -ceq 'Global\Agentmaster.profile.1389fba184fa59a1' -and $names[1] -ceq 'Local\Agentmaster.profile.1389fba184fa59a1') "names: C:\Users\x\.agentmaster's are the literal the m5 harness pins (got $($names -join ', '))"
    $spelled = @(Get-ProfileLockNames 'c:/users/X/.agentmaster/')
    Assert (($spelled -join '|') -ceq ($names -join '|')) 'names: two spellings of one folder share both names'
    $devNames = @(Get-ProfileLockNames 'C:\Users\x\.agentmaster-dev')
    Assert ($devNames[0] -cne $names[0] -and $devNames[1] -cne $names[1]) 'names: the release and dev profiles keep separate names'
    # U+00C4 and U+00E4 (A and a with diaeresis), built from code points so this file stays ASCII.
    $upper = @(Get-ProfileLockNames ('C:\Users\' + [char]0x00C4))
    $lower = @(Get-ProfileLockNames ('C:\Users\' + [char]0x00E4))
    Assert ($upper[0] -cne $lower[0]) 'names: only A-Z is lower-cased, as in the app'

    # ---- the profile a launch opens ---------------------------------------------------------------------------
    $exe = Join-Path $scratch 'layout'
    $homeDir = Join-Path $scratch 'home'
    New-Item -ItemType Directory -Path $exe, $homeDir | Out-Null
    $family = 'Agentmaster_56k4f06dsfp9r'
    $devFamily = 'AgentmasterDev_56k4f06dsfp9r'

    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq "$homeDir\.agentmaster" -and $r.Source -eq 'the default') "profile: nothing set -> the release default (got '$($r.Dir)', $($r.Source))"
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $devFamily -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq "$homeDir\.agentmaster-dev") "profile: nothing set -> the dev default for the AgentmasterDev family (got '$($r.Dir)')"

    $map = Join-Path $homeDir '.agentmaster.profiles'
    $text = "# Agentmaster profile map`r`n$devFamily=D:\dev-profile`r`n$family=D:\first`r`nagentmaster_56k4f06dsfp9r=D:\wrong-case`r`n`r`n$family=D:\second  `r`n"
    [IO.File]::WriteAllText($map, $text, [Text.UTF8Encoding]::new($true))
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq 'D:\second' -and $r.Source -like 'the home map*') "profile: the home map's LAST line of the family wins, past a BOM, trailing spaces dropped, a key in another case ignored (got '$($r.Dir)')"
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $devFamily -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq 'D:\dev-profile') "profile: each family reads its own line (got '$($r.Dir)')"

    New-Item -ItemType File -Path (Join-Path $exe '.portable') | Out-Null
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq (Join-Path $exe 'profile')) "profile: a .portable marker with no pointer -> <exe>\profile, ahead of the home map (got '$($r.Dir)')"

    $pointer = Join-Path $exe 'profile.path'
    [IO.File]::WriteAllText($pointer, "# the pointer`n`n   sub\..\my-profile  `n")
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq (Join-Path $exe 'my-profile')) "profile: a relative pointer line resolves against the exe folder, normalized, ahead of the marker (got '$($r.Dir)')"
    [IO.File]::WriteAllText($pointer, "E:/elsewhere/./profile`r`n")
    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile ''
    Assert ($r.Dir -ceq 'E:\elsewhere\profile') "profile: an absolute pointer line is taken as is, normalized (got '$($r.Dir)')"

    $r = Resolve-LaunchProfileDir -ExeDir $exe -FamilyName $family -HomeDir $homeDir -SavedProfile 'F:\saved'
    Assert ($r.Dir -ceq 'F:\saved') 'profile: the saved AGENTMASTER_PROFILE comes first'
    Assert ((Get-SavedProfileVariable) -is [string]) 'profile: the saved environment reads as a string, set or not'

    # ---- the lock, as the app's guard sees it ---------------------------------------------------------------
    $stamp = "$PID.$([Environment]::TickCount64)"
    $testNames = @("Global\Agentmaster.swaplocktest.$stamp", "Local\Agentmaster.swaplocktest.$stamp")
    Assert ((Get-GuardVerdict $testNames[0]) -eq 'acquired') 'kernel: a fresh test name is free'
    Assert ((Get-ProfileLockNameState $testNames[0]) -eq 'free') 'probe: a free name reads free'
    Enter-ProfileLock $testNames
    Assert ($script:profileLocks.Count -eq 2) 'lock: both names are held'
    Assert (@($script:steps | Where-Object { $_ -like 'lock     holding*made by the swap*' }).Count -eq 1) 'lock: the line says which names the swap made itself'
    Assert ((Get-GuardVerdict $testNames[0]) -eq 'held elsewhere') 'lock: while the swap holds the machine-wide name, the guard reads it held elsewhere, so a launch exits'
    Assert ((Get-GuardVerdict $testNames[1]) -eq 'held elsewhere') 'lock: ...and the session-local one, which builds before 2026-11-23 check'
    Assert ((Get-ProfileLockNameState $testNames[0]) -eq 'held') 'probe: a held name reads held, and the probe leaves it held'
    Assert ((Get-GuardVerdict $testNames[0]) -eq 'held elsewhere') 'probe: ...still held after the probe closed its handle'
    Exit-ProfileLock
    Assert ($script:profileLocks.Count -eq 0) 'lock: released'
    Assert ((Get-GuardVerdict $testNames[0]) -eq 'acquired') 'lock: once released, the name is free again, so the new version can take its profile'
    Exit-ProfileLock
    Assert ($script:profileLocks.Count -eq 0 -and @($script:steps | Where-Object { $_ -eq 'lock     released' }).Count -eq 1) 'lock: a second release is harmless and prints nothing'

    # ---- launches made during the swap ------------------------------------------------------------------------
    $guiNames = @('Agentmaster.exe')
    $guiIds = @(100)
    $stopAt = (Get-Date).AddSeconds(-30)
    $census = @(
        [pscustomobject]@{ Name = 'Agentmaster.exe'; ProcessId = 100; CreationDate = (Get-Date).AddDays(-5) }   # the stopped GUI, still exiting
        [pscustomobject]@{ Name = 'Agentmaster.exe'; ProcessId = 300; CreationDate = (Get-Date).AddSeconds(-5) } # a launch during the swap
        [pscustomobject]@{ Name = 'OpenConsole.exe'; ProcessId = 400; CreationDate = (Get-Date).AddDays(-5) }   # a host still draining
    )
    $launches = @(Get-LaunchDuringSwap $census)
    Assert ($launches.Count -eq 1 -and $launches[0].ProcessId -eq 300) 'launch: only an app process the swap did not stop counts (not the stopped GUI, not a host)'

    # Stop-Process replaced by a recorder, so nothing real is stopped (a function wins over the cmdlet of its name).
    $script:stopped = [System.Collections.Generic.List[int]]::new()
    <#
    .SYNOPSIS
        Stands in for Stop-Process: records the id instead of stopping anything.
    .PARAMETER Id
        The process id.
    .PARAMETER Force
        Accepted, as the swap passes it; ignored.
    #>
    function Stop-Process {
        [CmdletBinding()]
        param([int]$Id, [switch]$Force)
        $script:stopped.Add($Id)
    }

    Enter-ProfileLock $testNames
    $threw = $null
    try { Close-LaunchDuringSwap $launches } catch { $threw = $_.Exception.Message }
    Assert ($null -eq $threw) "close: with the lock held it never ends the swap (got: $threw)"
    Assert ($script:stopped -contains 300 -and $script:stopped.Count -eq 1) 'close: with the lock held, a launch during the swap is stopped, and nothing else'
    Assert ($script:closedPids.Contains(300)) 'close: ...remembered'
    Assert (@($result.LaunchesClosed).Count -eq 1 -and $result.LaunchesClosed[0] -like 'Agentmaster.exe#300@*') "close: ...and listed in the result (got $($result.LaunchesClosed -join ', '))"
    Assert (@($script:steps | Where-Object { $_ -like 'closed   Agentmaster.exe#300*' }).Count -eq 1) 'close: ...and printed'
    Assert (@(Get-LaunchDuringSwap $census).Count -eq 0) 'launch: a closed launch is not counted again'
    Exit-ProfileLock

    $script:closedPids.Clear()
    $script:stopped.Clear()
    $result.LaunchesClosed = @()
    $threw = $null
    try { Close-LaunchDuringSwap $launches } catch { $threw = $_.Exception.Message }
    Assert ($threw -like '*started again during the swap*Agentmaster.exe#300*') "close: with no lock held, a launch during the swap ends the swap (got: $threw)"
    Assert ($script:stopped.Count -eq 0) 'close: ...and is never stopped, since it may own the profile'
    Assert (@($script:steps | Where-Object { $_ -like 'LAUNCH DURING THE SWAP:*' }).Count -eq 1) 'close: ...and the transcript says why'
    $threw = $null
    try { Close-LaunchDuringSwap $launches -WhenLockedOnly } catch { $threw = $_.Exception.Message }
    Assert ($null -eq $threw -and $script:stopped.Count -eq 0) 'close: -WhenLockedOnly with no lock held does nothing and never throws'
    Close-LaunchDuringSwap @()
    Assert ($script:stopped.Count -eq 0) 'close: an empty list does nothing'

    # ---- the register retry's line ----------------------------------------------------------------------------
    Assert ((Format-ProcessesLeft $null) -like 'unknown*census failed') 'retry line: a failed census reads unknown'
    Assert ((Format-ProcessesLeft @()) -eq '0 process(es) left under the old folder') 'retry line: nothing left'
    $line = Format-ProcessesLeft $census
    Assert ($line -like '3 process(es) left under the old folder: Agentmaster.exe#100, Agentmaster.exe#300 started *, after the stop, OpenConsole.exe#400') "retry line: each process named, one started after the stop marked (got: $line)"
    $many = @(1..8 | ForEach-Object { [pscustomobject]@{ Name = 'OpenConsole.exe'; ProcessId = $_; CreationDate = (Get-Date).AddDays(-1) } })
    Assert ((Format-ProcessesLeft $many) -like '8 process(es) left*, and 2 more') 'retry line: at most six named, then the rest counted'
}
finally {
    # A failed check must not leave a test name held or a scratch folder behind.
    Exit-ProfileLock
    Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
}

$color = if ($script:failures) { 'Red' } else { 'Green' }
Write-Host ("{0} check(s), {1} failure(s)" -f $script:checks, $script:failures) -ForegroundColor $color
exit $script:failures
