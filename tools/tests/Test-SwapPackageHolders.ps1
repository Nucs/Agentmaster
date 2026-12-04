#Requires -Version 7
<#
.SYNOPSIS
    Tests the swap's process census and what it does about the old package's other holders: the native census (no
    WMI), the retry lines that name every holder, and the CLI calls it ends before the register (item 5 of the
    2026-12-04 hazard audit).

.DESCRIPTION
    Loads the functions under test from tools\Swap-AgentmasterLayout.ps1's syntax tree (the script itself never runs)
    into this script's scope, where the state they read lives as it lives in the swap's scope ($pkg, $oldDir, $result,
    $cliImageNames, $cliGraceSec, $script:triedCliPids).
      - Get-ProcessCensus, for real: this process's row against WMI's (the oracle for the fields the swap reads), two
        reads of one process's start time compare equal (the stopped-GUI match relies on it), packaged processes carry
        their package, and the native census sees what WMI sees.
      - Get-ProcessUnder, Get-HoldersOutsideOrNull, Format-HoldersOutside and Format-PackageInUse, over a stand-in
        census: the folder prefix, the holders found by their package outside the old folder (a dllhost.exe surrogate),
        a failed census, the wording.
      - Get-CliCalls and Stop-CliCalls, with stand-ins for the census, Stop-Process, Get-Process and Start-Sleep: which
        images are CLI calls, the grace after the drain (a call that ends by itself is left alone), a call that refuses
        (named once, never counted as ended), a call gone by itself, a failed census.
    Exit code: 0 when every check passed, 1 otherwise.

.PARAMETER SwapScript
    The swap script to test (default: the checkout's). For a negative control: a copy without the change must fail.

.EXAMPLE
    pwsh -NoProfile -File tools\tests\Test-SwapPackageHolders.ps1
#>
param([string]$SwapScript = (Join-Path $PSScriptRoot '..\Swap-AgentmasterLayout.ps1'))
$ErrorActionPreference = 'Stop'
$script:checks = 0
$script:failures = 0

<#
.SYNOPSIS
    Records one check and prints a failed one.
.PARAMETER Condition
    Whether the check passed (PowerShell's truth: an empty -match result fails).
.PARAMETER What
    What was checked.
#>
function Assert($Condition, [string]$What) {
    $script:checks++
    if ([bool]$Condition) { Write-Host "  ok    $What" }
    else { $script:failures++; Write-Host "  FAIL  $What" -ForegroundColor Red }
}

Write-Host 'Swap-AgentmasterLayout.ps1, the census and the package''s other holders:'
$ast = [System.Management.Automation.Language.Parser]::ParseFile((Resolve-Path -LiteralPath $SwapScript).Path, [ref]$null, [ref]$null)
$definitions = @{}
foreach ($fn in $ast.FindAll({ param($n) $n -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)) {
    $definitions[$fn.Name] = $fn.Extent.Text
}
$underTest = 'Initialize-ProcessCensus', 'Get-ProcessCensus', 'Get-FolderPrefixes', 'Test-PathUnder', 'Get-ProcessUnder',
'Format-ProcessesLeft', 'Get-HoldersOutsideOrNull', 'Format-HoldersOutside', 'Format-PackageInUse', 'Get-CliCalls', 'Stop-CliCalls'
foreach ($name in $underTest) {
    Assert ($definitions.ContainsKey($name)) "functions: the swap script defines $name"
    # Dot-sourced, so each lands in THIS script's scope, beside the state it reads.
    if ($definitions.ContainsKey($name)) { . ([scriptblock]::Create($definitions[$name])) }
}

$script:steps = [System.Collections.Generic.List[string]]::new()
<#
.SYNOPSIS
    Stands in for the swap's Write-Step: keeps each line for the checks.
.PARAMETER Message
    The line.
#>
function Write-Step([string]$Message) { $script:steps.Add($Message) }

# ---- the real census ---------------------------------------------------------------------------------------------
if ($definitions.ContainsKey('Get-ProcessCensus')) {
    $rows = @(Get-ProcessCensus)
    $wmi = @(Get-CimInstance Win32_Process)
    $mine = $rows | Where-Object { $_.ProcessId -eq $PID } | Select-Object -First 1
    $mineWmi = $wmi | Where-Object { $_.ProcessId -eq $PID } | Select-Object -First 1
    Assert ($rows.Count -gt 50 -and [math]::Abs($rows.Count - $wmi.Count) -le [math]::Max(10, $wmi.Count / 10)) "census: lists every process ($($rows.Count) natively, $($wmi.Count) through WMI)"
    Assert ($mine -and $mine.Name -eq $mineWmi.Name -and $mine.ExecutablePath -eq $mineWmi.ExecutablePath) "census: this process's name and path are WMI's ($($mine.Name), $($mine.ExecutablePath))"
    Assert ($mine -and $mine.ParentProcessId -eq $mineWmi.ParentProcessId) "census: its parent is WMI's ($($mine.ParentProcessId))"
    Assert ($mine -and [math]::Abs(($mine.CreationDate - $mineWmi.CreationDate).TotalSeconds) -lt 1) "census: its start time is WMI's ($($mine.CreationDate.ToString('HH:mm:ss.fff')) vs $($mineWmi.CreationDate.ToString('HH:mm:ss.fff')))"
    $again = @(Get-ProcessCensus) | Where-Object { $_.ProcessId -eq $PID } | Select-Object -First 1
    Assert ($again -and $again.CreationDate -eq $mine.CreationDate) 'census: two reads of one process give the same start time, to the tick (the stopped-GUI match compares them)'
    $packaged = @($rows | Where-Object { $_.PackageFullName -match '^[^_]+_[^_]+_[^_]*_[^_]*_[a-z0-9]{13}$' })
    Assert ($packaged.Count -gt 0) "census: packaged processes carry their package ($($packaged.Count), e.g. $($packaged[0].Name): $($packaged[0].PackageFullName))"
    Assert (@($rows | Where-Object { -not $_.PackageFullName -and $_.ProcessId -eq $PID }).Count -eq 1) 'census: a process without a package has none (this pwsh)'
    # By process: WMI gives the path a process was started by, the census the kernel's name with links resolved
    # ("...\Catalog\current\..." against "...\Catalog\versions\...\", "...\bin\..\usr\bin\..." against "...\usr\bin\..."),
    # so the spellings may differ while both read a path.
    $byId = @{}
    foreach ($r in $rows) { $byId[$r.ProcessId] = $r }
    $both = @($wmi | Where-Object { $_.ExecutablePath -and $byId.ContainsKey([int]$_.ProcessId) })
    $read = @($both | Where-Object { $byId[[int]$_.ProcessId].ExecutablePath }).Count
    Assert ($read -ge $both.Count * 0.98) "census: reads a path for the processes WMI reads one for ($read of $($both.Count); a process may end between the two reads)"

    # A layout folder reached through a junction: WMI would name the process by the junction, the census by the real
    # folder. Get-ProcessUnder must find it under either spelling (Get-FolderPrefixes).
    $junctionRoot = Join-Path ([IO.Path]::GetTempPath()) ('swap-census-' + [guid]::NewGuid().ToString('n').Substring(0, 8))
    $realDir = Join-Path $junctionRoot 'real'
    $linkDir = Join-Path $junctionRoot 'link'
    $probe = $null
    try {
        New-Item -ItemType Directory -Path $realDir | Out-Null
        New-Item -ItemType Junction -Path $linkDir -Target $realDir | Out-Null
        Copy-Item -LiteralPath "$env:SystemRoot\System32\PING.EXE" -Destination (Join-Path $realDir 'PING.EXE')
        $probe = [System.Diagnostics.Process]::Start((Join-Path $linkDir 'PING.EXE'), '-n 30 127.0.0.1')
        Start-Sleep -Milliseconds 300
        $prefixes = @(Get-FolderPrefixes $linkDir)
        Assert ($prefixes.Count -eq 2 -and $prefixes[1] -like '*\real\') "prefixes: a junction folder is spelled both ways ($($prefixes -join ' | '))"
        Assert (@(Get-FolderPrefixes $realDir).Count -eq 1) 'prefixes: a plain folder is spelled once'
        $viaLink = @(Get-ProcessUnder $linkDir @('PING.EXE'))
        $viaReal = @(Get-ProcessUnder $realDir @('PING.EXE'))
        Assert ($viaLink.Count -eq 1 -and $viaLink[0].ProcessId -eq $probe.Id) "folder: a process started through a junction is found under the junction ($($viaLink[0].ExecutablePath))"
        Assert ($viaReal.Count -eq 1 -and $viaReal[0].ProcessId -eq $probe.Id) 'folder: and under the real folder'
        Assert (@(Get-ProcessUnder ($realDir + '-B') @()).Count -eq 0 -and (Test-PathUnder 'C:\x\real-B\a.exe' @('C:\x\real\')) -eq $false) 'folder: a sibling whose name starts the same never matches'
    }
    finally {
        # Kill throws only when the probe has ended already, which is what the clean-up wants anyway.
        if ($probe) { try { $probe.Kill() } catch { Write-Host "  (the probe had ended: $($_.Exception.Message))" }; [void]$probe.WaitForExit(5000) }
        # The junction is removed as a link (never followed), then the real folder.
        if (Test-Path -LiteralPath $linkDir) { [IO.Directory]::Delete($linkDir) }
        if (Test-Path -LiteralPath $junctionRoot) { Remove-Item -LiteralPath $junctionRoot -Recurse -Force }
    }
}

# ---- the folder and the holders, over a stand-in census ----------------------------------------------------------
$oldDir = 'Q:\layouts\Release'
$pkg = [pscustomobject]@{ PackageFullName = 'Agentmaster_0.8.0.19_x64__56k4f06dsfp9r' }
$script:fakeCensus = @()
$script:censusFails = $false
<#
.SYNOPSIS
    Stands in for Get-ProcessCensus (defined after the real one's checks, so it replaces it): the scripted rows.
.OUTPUTS
    $script:fakeCensus's rows; throws when $script:censusFails.
#>
function Get-ProcessCensus {
    if ($script:censusFails) { throw 'the snapshot failed (test)' }
    $script:fakeCensus
}
<#
.SYNOPSIS
    A stand-in census row.
.PARAMETER Id
    The process id.
.PARAMETER Name
    The image name.
.PARAMETER Path
    The image's full path ($null: unreadable).
.PARAMETER Package
    The package it runs as ($null: none).
.OUTPUTS
    [pscustomobject] with the census's fields.
#>
function New-Row([int]$Id, [string]$Name, [string]$Path, [string]$Package = $null) {
    [pscustomobject]@{ ProcessId = $Id; ParentProcessId = 1; Name = $Name; ExecutablePath = $Path; CreationDate = (Get-Date).AddMinutes(-1); PackageFullName = $Package }
}
$old = $pkg.PackageFullName
$script:fakeCensus = @(
    (New-Row 10 'Agentmaster.exe' 'Q:\layouts\Release\Agentmaster.exe' $old)
    (New-Row 11 'OpenConsole.exe' 'Q:\layouts\Release\OpenConsole.exe' $old)
    (New-Row 12 'Agentmaster.exe' 'Q:\layouts\Release-B\Agentmaster.exe' 'Agentmaster_0.8.0.18_x64__56k4f06dsfp9r')
    (New-Row 13 'dllhost.exe' 'C:\Windows\System32\dllhost.exe' $old)
    (New-Row 14 'dllhost.exe' 'C:\Windows\System32\dllhost.exe' 'Microsoft.Windows.Photos_1.0_x64__8wekyb3d8bbwe')
    (New-Row 15 'odd.exe' $null $old)
)
$under = @(Get-ProcessUnder $oldDir @())
Assert (($under | ForEach-Object ProcessId) -join ',' -eq '10,11') 'folder: Release lists its own two processes, never Release-B''s'
Assert ((@(Get-ProcessUnder $oldDir @('OpenConsole.exe')) | ForEach-Object ProcessId) -join ',' -eq '11') 'folder: a name filter keeps only that image'
$outside = Get-HoldersOutsideOrNull
Assert ((@($outside) | ForEach-Object ProcessId) -join ',' -eq '13,15') 'holders: the old package''s processes outside the old folder (a surrogate, one whose path cannot be read), never another package''s'
$text = Format-HoldersOutside $outside
Assert ($text -like 'held from outside it: dllhost.exe#13 in C:\Windows\System32 (a COM surrogate, such as Explorer''s folder menu handler), odd.exe#15 in a folder that cannot be read') "holders: the wording ($text)"
Assert ((Format-HoldersOutside @()) -eq '' -and (Format-HoldersOutside $null) -eq '') 'holders: none, or a failed census, adds nothing'
$many = @(1..8 | ForEach-Object { New-Row (100 + $_) 'dllhost.exe' 'C:\Windows\System32\dllhost.exe' $old })
Assert ((Format-HoldersOutside $many) -like '*, and 2 more') 'holders: at most six named, then the rest counted'
$line = Format-PackageInUse $under
Assert ($line -like '2 process(es) left under the old folder: Agentmaster.exe#10, OpenConsole.exe#11; held from outside it: dllhost.exe#13*') "retry line: the folder's processes, then the holders outside ($line)"
$script:fakeCensus = @((New-Row 11 'OpenConsole.exe' 'Q:\layouts\Release\OpenConsole.exe' $old))
Assert ((Format-PackageInUse @($script:fakeCensus)) -eq '1 process(es) left under the old folder: OpenConsole.exe#11') 'retry line: no holder outside leaves the line as it was'
$script:censusFails = $true
Assert ($null -eq (Get-HoldersOutsideOrNull)) 'holders: a failed census reads $null (never a throw)'
Assert ((Format-PackageInUse @()) -eq '0 process(es) left under the old folder') 'retry line: a failed holder census adds nothing'
$script:censusFails = $false
$savedPkg = $pkg; $pkg = $null
Assert ($null -eq (Get-HoldersOutsideOrNull)) 'holders: no old package (never registered) reads $null'
$pkg = $savedPkg

# ---- the CLI calls, with stand-ins ---------------------------------------------------------------------------------
$cliImageNames = @('wtd.exe', 'agentmaster-cli.exe', 'elevate-shim.exe')
$cliGraceSec = 0.3
$script:triedCliPids = [System.Collections.Generic.HashSet[int]]::new()
$result = [pscustomobject]@{ CliCallsEnded = @() }
$script:stopped = [System.Collections.Generic.List[int]]::new()
$script:refusing = [System.Collections.Generic.HashSet[int]]::new()
$script:goneByItself = [System.Collections.Generic.HashSet[int]]::new()
$script:censuses = [System.Collections.Generic.Queue[object]]::new()
<#
.SYNOPSIS
    Stands in for Stop-Process: records the id; a refusing process throws (administrator rights), a gone one throws
    "not found".
.PARAMETER Id
    The process id.
.PARAMETER Force
    Accepted, as the real cmdlet's.
#>
function Stop-Process {
    # Advanced, so it takes -ErrorAction as the swap passes it to the real cmdlet.
    [CmdletBinding()] param([int]$Id, [switch]$Force)
    if ($script:refusing.Contains($Id)) { throw "Access is denied (test, $Id)" }
    if ($script:goneByItself.Contains($Id)) { throw "Cannot find a process with the process identifier $Id (test)" }
    $script:stopped.Add($Id)
}
<#
.SYNOPSIS
    Stands in for Get-Process -Id: a refusing process still runs; any other is gone.
.PARAMETER Id
    The process id.
.OUTPUTS
    A stand-in object for a refusing process, else nothing.
#>
function Get-Process {
    # Advanced, so it takes -ErrorAction as the swap passes it to the real cmdlet.
    [CmdletBinding()] param([int]$Id)
    if ($script:refusing.Contains($Id)) { [pscustomobject]@{ Id = $Id } }
}
<#
.SYNOPSIS
    Stands in for Start-Sleep: 10 ms, so the grace's real clock moves without slowing the test.
#>
function Start-Sleep { [System.Threading.Thread]::Sleep(10) }
<#
.SYNOPSIS
    Stands in for the swap's census during the grace: hands out the queued censuses, then repeats the last one.
.PARAMETER Folder
    Accepted, as the real function's (the old folder); not read.
.PARAMETER Names
    Accepted, as the real function's (an image filter); not read.
.PARAMETER What
    Accepted, as the real function's (the census's name for its failure line); not read.
.OUTPUTS
    The next census as ONE array object, or $null for a queued 'FAILED'.
#>
function Get-ProcessUnderOrNull([string]$Folder, [string[]]$Names, [string]$What) {
    if ($script:censuses.Count) { $script:lastCensus = $script:censuses.Dequeue() }
    if ($script:lastCensus -is [string] -and $script:lastCensus -eq 'FAILED') { return $null }
    return , @($script:lastCensus)
}
$wtd = New-Row 21 'wtd.exe' 'Q:\layouts\Release\wtd.exe' $old
$cli = New-Row 22 'agentmaster-cli.exe' 'Q:\layouts\Release\agentmaster-cli.exe' $old
$elev = New-Row 23 'elevate-shim.exe' 'Q:\layouts\Release\elevate-shim.exe' $old
$hostRow = New-Row 24 'OpenConsole.exe' 'Q:\layouts\Release\OpenConsole.exe' $old
$gui = New-Row 25 'Agentmaster.exe' 'Q:\layouts\Release\Agentmaster.exe' $old

Assert ((@(Get-CliCalls @($wtd, $cli, $elev, $hostRow, $gui)) | ForEach-Object ProcessId) -join ',' -eq '21,22,23') 'CLI: wtd.exe, agentmaster-cli.exe and elevate-shim.exe are CLI calls; a host and the GUI never'
Stop-CliCalls @($wtd, $cli, $hostRow, $gui)
Assert (($script:stopped -join ',') -eq '21,22') 'CLI: without a grace, every CLI call is ended at once, and nothing else'
Assert ((@($result.CliCallsEnded) -join ' ') -like 'wtd.exe#21@* agentmaster-cli.exe#22@*') 'CLI: the result lists them'
Assert (($script:steps | Where-Object { $_ -like 'ended    CLI call(s)*wtd.exe#21*agentmaster-cli.exe#22*' }).Count -eq 1) 'CLI: one line names them'
$script:stopped.Clear(); $script:steps.Clear()
Stop-CliCalls @($wtd, $cli)
Assert ($script:stopped.Count -eq 0 -and $script:steps.Count -eq 0) 'CLI: a call tried once is not tried again (the next register attempt)'

$script:triedCliPids.Clear(); $script:stopped.Clear(); $script:steps.Clear(); $result.CliCallsEnded = @()
$script:censuses.Clear(); $script:lastCensus = $null
# The grace: the call in flight ends by itself after two census reads.
$script:censuses.Enqueue(@($cli)); $script:censuses.Enqueue(@())
$clock = [Diagnostics.Stopwatch]::StartNew()
Stop-CliCalls @($cli) -Grace
Assert ($script:stopped.Count -eq 0 -and $script:steps.Count -eq 0 -and $clock.Elapsed.TotalSeconds -lt 0.3) 'CLI grace: a call that ends by itself within the grace is left alone'
$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue(@($cli))
$clock.Restart()
Stop-CliCalls @($cli) -Grace
Assert (($script:stopped -join ',') -eq '22' -and $clock.Elapsed.TotalSeconds -ge 0.3) "CLI grace: a call still running when the grace is over is ended ($([math]::Round($clock.Elapsed.TotalSeconds, 2)) s)"
$script:triedCliPids.Clear(); $script:stopped.Clear(); $script:steps.Clear()
$script:censuses.Clear(); $script:lastCensus = $null
$script:censuses.Enqueue('FAILED')
Stop-CliCalls @($cli) -Grace
Assert (($script:stopped -join ',') -eq '22') 'CLI grace: failed censuses keep the last list; the call is ended when the grace is over'

$script:triedCliPids.Clear(); $script:stopped.Clear(); $script:steps.Clear(); $result.CliCallsEnded = @()
[void]$script:refusing.Add(23); [void]$script:goneByItself.Add(21)
Stop-CliCalls @($wtd, $elev)
Assert ((@($result.CliCallsEnded) -join ' ') -like 'wtd.exe#21@*' -and @($result.CliCallsEnded).Count -eq 1) 'CLI: a call gone by itself counts as ended; one that refused does not'
Assert (($script:steps | Where-Object { $_ -like 'CLI call(s) that refused to end: elevate-shim.exe#23*forced attempt*' }).Count -eq 1) 'CLI: one that refused is named, with the forced attempt as its way out'
$script:steps.Clear()
Stop-CliCalls @($wtd, $elev)
Assert ($script:steps.Count -eq 0) 'CLI: one that refused is named once, not at every register attempt'
$script:steps.Clear()
Stop-CliCalls $null -Grace
Assert ($script:steps.Count -eq 0) 'CLI: a failed census does nothing'

Write-Host ('{0} check(s), {1} failure(s)' -f $script:checks, $script:failures)
exit $(if ($script:failures) { 1 } else { 0 })
