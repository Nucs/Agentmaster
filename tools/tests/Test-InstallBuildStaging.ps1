#Requires -Version 7
<#
.SYNOPSIS
    Tests install-build.ps1's staging: the build is checked inside its zip before the waits, and unpacked into the free
    layout folder only under the build-launch mutex, right before the swap (item 4 of the 2026-12-04 hazard audit).

.DESCRIPTION
    Runs buildserver\steps\install\install-build.ps1 end to end in a sandbox folder, never against an instance:
      - the registration is a stand-in Get-AppxPackage (a global function, which wins over the Appx cmdlet) reading
        appx.json in the sandbox;
      - the instance's two layout folders are the sandbox's Run (the "running" build) and Free;
      - the zips are small synthetic layouts, every entry with the "./" prefix the build VM's archiver writes;
      - the build-launch mutex is a stand-in am-lock.sh that runs the scenario's hook when the lock is granted: the hook
        stands for what happened while the install waited (a local build into the free folder, a cancel, a process
        started from it);
      - the swap is a stand-in that writes down which layout it was handed (which build's commit its TerminalApp.dll
        bakes, how many files, whether the local build's marker is there) and moves the registration on success.
    Each scenario runs install-build.ps1 in a pwsh of its own (the script ends with `exit`).

    Scenarios: a normal install; a local build during the wait (moved aside and kept, the checked build swapped in); a
    dry run (staged at once and put back, no lock taken); a bad zip (refused before anything is unpacked or locked); a
    cancel during the wait (nothing staged); a process running from the free folder under the lock (refused, nothing
    moved); a swap that refuses before its stop after a local build (the local build comes back).
    Plus a unit check of the zip mirror (Get-ZipLayoutFiles, loaded from the script's syntax tree): it names exactly the
    files .NET's extraction writes, for odd entry names, and lists an entry outside the folder and a duplicate.

    Exit code: 0 when every check passed, 1 otherwise.

.PARAMETER RealZip
    Optional: a real layout zip (`amb fetch <build id> --kind layout-zip`). The mirror is then also compared with an
    actual extraction of it into the sandbox (a release layout: ~230 MB, ~4 s).

.PARAMETER Scratch
    The folder the sandbox is made in (default: the temp folder). The sandbox is a new folder in it, removed at the end
    unless -Keep.

.PARAMETER Keep
    Keep the sandbox (its per-scenario logs) for inspection.

.PARAMETER InstallScript
    The install-build.ps1 to test (default: the checkout's). For a negative control: a copy without the fix must fail.

.PARAMETER Child
    Internal: run one install-build.ps1 in a prepared sandbox, with the stand-in Get-AppxPackage defined first.

.PARAMETER Sandbox
    Internal (-Child): the sandbox folder.

.PARAMETER ZipPath
    Internal (-Child): the build's zip.

.PARAMETER ZipSha
    Internal (-Child): the zip's SHA-256.

.PARAMETER Commit
    Internal (-Child): the build's commit.

.PARAMETER DryRunInstall
    Internal (-Child): run install-build.ps1 with -DryRun.

.EXAMPLE
    pwsh -NoProfile -File tools\tests\Test-InstallBuildStaging.ps1
.EXAMPLE
    pwsh -NoProfile -File tools\tests\Test-InstallBuildStaging.ps1 -RealZip Q:\buildserver\out\x20261203-1\Agentmaster_0.0.1.0_x64_layout.zip -Scratch Q:\tmp
#>
param(
    [string]$RealZip,
    [string]$Scratch = [IO.Path]::GetTempPath(),
    [switch]$Keep,
    [string]$InstallScript = (Join-Path $PSScriptRoot '..\..\buildserver\steps\install\install-build.ps1'),
    [switch]$Child,
    [string]$Sandbox,
    [string]$ZipPath,
    [string]$ZipSha,
    [string]$Commit,
    [switch]$DryRunInstall
)
$ErrorActionPreference = 'Stop'
$installScript = (Resolve-Path -LiteralPath $InstallScript).Path

if ($Child) {
    <#
    .SYNOPSIS
        Stand-in for the Appx module's Get-AppxPackage: the registration in the sandbox's appx.json.
    .DESCRIPTION
        A global function, so install-build.ps1 (a child scope) finds it before the cmdlet. The stand-in swap rewrites
        appx.json when it "registers" the new folder.
    .PARAMETER Name
        The package name; another name returns nothing.
    .OUTPUTS
        [pscustomobject] with the properties install-build.ps1 reads (Name, InstallLocation, Version, IsDevelopmentMode,
        PackageFullName), or nothing.
    #>
    function global:Get-AppxPackage([string]$Name) {
        $s = Get-Content -LiteralPath (Join-Path $env:AMB_TEST_SANDBOX 'appx.json') -Raw | ConvertFrom-Json
        if ($Name -and $Name -ne $s.Name) { return }
        [pscustomobject]@{
            Name = $s.Name; InstallLocation = $s.InstallLocation; Version = [version]$s.Version; IsDevelopmentMode = $true
            PackageFullName = "$($s.Name)_$($s.Version)_x64__test"
        }
    }
    # The instance's profile is looked up under %USERPROFILE% (its hooks.log for the watch): the sandbox has none, so
    # nothing outside the sandbox is read.
    $env:USERPROFILE = $Sandbox
    $params = @{
        Instance = 'production'; Package = 'Agentmaster'; CliInstance = 'release'
        Slots = "$Sandbox\Run;$Sandbox\Free"; Zip = $ZipPath; Sha256 = $ZipSha; BuildId = 't20261204-1'; Commit = $Commit
        SwapScript = "$Sandbox\fake-swap.ps1"; LockScript = "$Sandbox\fake-lock.sh"; RequestId = 'rTEST'
        WatchSeconds = 0; Result = "$Sandbox\install.json"; CancelFile = "$Sandbox\cancel"
    }
    if ($DryRunInstall) { $params.DryRun = $true }
    & $installScript @params
    exit $LASTEXITCODE
}

$script:passed = 0
$script:failed = 0

<#
.SYNOPSIS
    Records one check and prints it.
.PARAMETER Condition
    Whether the check passed, as PowerShell reads truth: a -match over a file's lines gives the matching lines, so an
    empty result fails and any match passes (a [bool] parameter would refuse such an array).
.PARAMETER What
    What was checked.
#>
function Assert($Condition, [string]$What) {
    if ([bool]$Condition) { $script:passed++; Write-Host "  ok    $What" }
    else { $script:failed++; Write-Host "  FAIL  $What" -ForegroundColor Red }
}

<#
.SYNOPSIS
    Writes a zip with the given entries.
.PARAMETER Path
    The zip to write (replaced).
.PARAMETER Entries
    Hashtables with Name (the entry's name, as stored) and Bytes (its content; $null for a directory entry).
#>
function New-TestZip([string]$Path, $Entries) {
    $fs = [IO.File]::Create($Path)
    $zip = [IO.Compression.ZipArchive]::new($fs, [IO.Compression.ZipArchiveMode]::Create, $false)
    try {
        foreach ($e in $Entries) {
            $entry = $zip.CreateEntry($e.Name)
            if ($null -ne $e.Bytes) {
                $s = $entry.Open()
                try { $s.Write($e.Bytes, 0, $e.Bytes.Length) } finally { $s.Dispose() }
            }
        }
    }
    finally { $zip.Dispose() }
}

<#
.SYNOPSIS
    The entries of a synthetic layout: what install-build.ps1's checks look at, named as the build VM's archiver names
    them ("./" first, a "./" directory entry, a subfolder).
.PARAMETER Commit9
    The build's short commit: TerminalApp.dll bakes it as UTF-16LE text at an even offset, as the build-info header does;
    every other file's content names it too, so two builds differ in every file.
.PARAMETER Package
    The manifest's Identity Name.
.OUTPUTS
    Hashtables for New-TestZip.
#>
function Get-LayoutEntries([string]$Commit9, [string]$Package = 'Agentmaster') {
    $utf8Bom = [Text.UTF8Encoding]::new($true)
    $manifest = "<?xml version=`"1.0`" encoding=`"utf-8`"?>`r`n<Package xmlns=`"http://schemas.microsoft.com/appx/manifest/foundation/windows10`"><Identity Name=`"$Package`" Publisher=`"CN=Agentmaster`" Version=`"0.0.1.0`" ProcessorArchitecture=`"x64`" /></Package>"
    $dll = [IO.MemoryStream]::new()
    $head = [byte[]]::new(64); $head[0] = 0x4D; $head[1] = 0x5A
    $dll.Write($head, 0, 64)
    $info = [Text.Encoding]::Unicode.GetBytes("build-info $Commit9")
    $dll.Write($info, 0, $info.Length)
    $dll.Write([byte[]]::new(64), 0, 64)
    $entries = @(
        @{ Name = './'; Bytes = $null }
        @{ Name = './AppxManifest.xml'; Bytes = [byte[]]($utf8Bom.GetPreamble() + $utf8Bom.GetBytes($manifest)) }
        @{ Name = './TerminalApp.dll'; Bytes = $dll.ToArray() }
        @{ Name = './Images/'; Bytes = $null }
        @{ Name = './Images/Square44x44Logo.png'; Bytes = [Text.Encoding]::UTF8.GetBytes("png $Commit9") }
    )
    foreach ($k in 'Agentmaster.exe', 'Microsoft.Terminal.Control.dll', 'agentmaster-cli.exe', 'OpenConsole.exe', 'resources.pri') {
        $entries += @{ Name = "./$k"; Bytes = [Text.Encoding]::UTF8.GetBytes("stand-in $k of $Commit9") }
    }
    return $entries
}

<#
.SYNOPSIS
    A folder's listing with each file's content hash, to compare a folder before and after a run.
.PARAMETER Folder
    The folder.
.OUTPUTS
    [string] one "relative path|SHA-256" line per file, sorted; '<missing>' for a folder that does not exist.
#>
function Get-Listing([string]$Folder) {
    if (-not (Test-Path -LiteralPath $Folder)) { return '<missing>' }
    $prefix = $Folder.TrimEnd('\').Length + 1
    [string[]]$lines = @(Get-ChildItem -LiteralPath $Folder -Recurse -File -Force | ForEach-Object {
            '{0}|{1}' -f $_.FullName.Substring($prefix), (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        })
    [Array]::Sort($lines, [StringComparer]::Ordinal)
    return ($lines -join "`n")
}

<#
.SYNOPSIS
    Loads named functions from a script's syntax tree into this scope, without running the script.
.PARAMETER Path
    The script.
.PARAMETER Names
    The functions.
#>
function Import-ScriptFunctions([string]$Path, [string[]]$Names) {
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($Path, [ref]$null, [ref]$null)
    foreach ($n in $Names) {
        $f = $ast.Find({ param($a) $a -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $a.Name -eq $n }, $true)
        if (-not $f) { throw "no function $n in $Path" }
        . ([scriptblock]::Create($f.Extent.Text))
        Set-Item -Path "function:script:$n" -Value (Get-Item "function:$n").ScriptBlock
    }
}

Add-Type -AssemblyName System.IO.Compression.FileSystem
$sb = Join-Path $Scratch ('amb-install-staging-' + [guid]::NewGuid().ToString('n').Substring(0, 8))
New-Item -ItemType Directory -Path $sb | Out-Null
Write-Host "sandbox: $sb"
$pwshPath = (Get-Process -Id $PID).Path
$oldCommit = '1111111111111111111111111111111111111111'
$newCommit = 'abcdef1234567890abcdef1234567890abcdef12'
$oldShort = $oldCommit.Substring(0, 9)
$newShort = $newCommit.Substring(0, 9)

# The stand-ins. The swap records which layout it was handed (swap.log) and, unless told to refuse, "registers" it.
Set-Content -LiteralPath (Join-Path $sb 'fake-swap.ps1') -Encoding utf8NoBOM -Value @'
# Stand-in for tools\Swap-AgentmasterLayout.ps1 (Test-InstallBuildStaging.ps1): reports the layout it was handed, then
# "registers" it by moving the sandbox's appx.json; AMB_TEST_SWAP_REFUSE makes it refuse before any stop.
param([string]$LayoutDir, [string]$PackageName, [switch]$WhatIf, [switch]$InjectFailureAfterStop)
$sb = $env:AMB_TEST_SANDBOX
$text = [Text.Encoding]::Unicode.GetString([IO.File]::ReadAllBytes((Join-Path $LayoutDir 'TerminalApp.dll')))
$commit = if ($text.Contains($env:AMB_TEST_NEW_SHORT)) { 'new' } elseif ($text.Contains($env:AMB_TEST_OLD_SHORT)) { 'old' } else { 'other' }
$files = @(Get-ChildItem -LiteralPath $LayoutDir -Recurse -File -Force).Count
$marker = Test-Path -LiteralPath (Join-Path $LayoutDir 'local-build.txt')
$seen = "swap saw: commit=$commit files=$files marker=$marker whatif=$([bool]$WhatIf)"
Add-Content -LiteralPath (Join-Path $sb 'swap.log') -Value $seen
Write-Host $seen
if ($WhatIf) { return }
if ($env:AMB_TEST_SWAP_REFUSE) { throw 'the stand-in swap refuses (test)' }
Write-Host 'stopped  GUI pid(s) 4242'
$state = Get-Content -LiteralPath (Join-Path $sb 'appx.json') -Raw | ConvertFrom-Json
$state.InstallLocation = $LayoutDir
$state.Version = '0.0.1.101'
$state | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $sb 'appx.json')
Write-Host 'registered'
[pscustomobject]@{ NewLocation = $LayoutDir; NewVersion = '0.0.1.101'; DowntimeSeconds = 2; NewPid = $PID }
'@
# The lock: acquire runs the scenario's hook (what happened while the install waited), then grants; both verbs log.
Set-Content -LiteralPath (Join-Path $sb 'fake-lock.sh') -Encoding utf8NoBOM -Value @'
#!/usr/bin/env bash
# Stand-in for tools/am-lock.sh (Test-InstallBuildStaging.ps1): acquire runs AMB_TEST_LOCK_HOOK (a PowerShell script:
# what happened while the install waited) and prints a token; release records the token.
sb=$(cygpath -u "$AMB_TEST_SANDBOX")
case "$1" in
  acquire)
    echo "acquire" >> "$sb/lock.log"
    if [ -n "$AMB_TEST_LOCK_HOOK" ]; then "$(cygpath -u "$AMB_TEST_PWSH")" -NoProfile -File "$AMB_TEST_LOCK_HOOK" || exit 9; fi
    echo "[am-lock] acquired (test)" >&2
    echo "test-token-123"
    ;;
  release)
    echo "release $*" >> "$sb/lock.log"
    ;;
esac
'@
# The hooks.
Set-Content -LiteralPath (Join-Path $sb 'hook-localbuild.ps1') -Encoding utf8NoBOM -Value @'
# A local build into the free folder while the install waited: a new file, and TerminalApp.dll rewritten.
$free = Join-Path $env:AMB_TEST_SANDBOX 'Free'
Set-Content -LiteralPath (Join-Path $free 'local-build.txt') -Value 'a local build wrote here while the install waited'
[IO.File]::WriteAllBytes((Join-Path $free 'TerminalApp.dll'), [Text.Encoding]::Unicode.GetBytes('a local build'))
'@
Set-Content -LiteralPath (Join-Path $sb 'hook-cancel.ps1') -Encoding utf8NoBOM -Value @'
# The coordinator asked to cancel while the install waited.
Set-Content -LiteralPath (Join-Path $env:AMB_TEST_SANDBOX 'cancel') -Value 'cancel'
'@
Set-Content -LiteralPath (Join-Path $sb 'hook-busy.ps1') -Encoding utf8NoBOM -Value @'
# A process started from the free folder while the install waited (its pid goes to busy.pid for the clean-up).
$free = Join-Path $env:AMB_TEST_SANDBOX 'Free'
Copy-Item -LiteralPath "$env:SystemRoot\System32\PING.EXE" -Destination (Join-Path $free 'PING.EXE')
$p = Start-Process -FilePath (Join-Path $free 'PING.EXE') -ArgumentList '-n', '120', '127.0.0.1' -WindowStyle Hidden -PassThru
Set-Content -LiteralPath (Join-Path $env:AMB_TEST_SANDBOX 'busy.pid') -Value $p.Id
'@

# The builds: the running one (old) and the one to install (new), plus a bad one.
$oldZip = Join-Path $sb 'old.zip'
$newZip = Join-Path $sb 'new.zip'
$badZip = Join-Path $sb 'bad.zip'
New-TestZip $oldZip (Get-LayoutEntries $oldShort)
New-TestZip $newZip (Get-LayoutEntries $newShort)
# Bad: another identity, an entry outside the folder, one file named twice, no TerminalApp.dll.
$bad = @(Get-LayoutEntries $newShort 'AgentmasterDev' | Where-Object { $_.Name -ne './TerminalApp.dll' })
$bad += @{ Name = '../evil.txt'; Bytes = [byte[]](1, 2, 3) }
$bad += @{ Name = './dup.txt'; Bytes = [byte[]](1) }
$bad += @{ Name = './DUP.TXT'; Bytes = [byte[]](2) }
New-TestZip $badZip $bad
$newSha = (Get-FileHash -LiteralPath $newZip -Algorithm SHA256).Hash.ToLowerInvariant()
$badSha = (Get-FileHash -LiteralPath $badZip -Algorithm SHA256).Hash.ToLowerInvariant()

<#
.SYNOPSIS
    Puts the sandbox back to its starting state: Run holds the old build (without its CLI, so install-build.ps1 reads
    no real profile's sessions), Free holds an older build, the registration names Run, and every log is gone.
.OUTPUTS
    [string] Free's listing at the start.
#>
function Reset-Sandbox {
    foreach ($n in 'Run', 'Free') { if (Test-Path -LiteralPath "$sb\$n") { Remove-Item -LiteralPath "$sb\$n" -Recurse -Force } }
    Get-ChildItem -LiteralPath $sb -Directory -Filter 'Free.amb-prev-*' | Remove-Item -Recurse -Force
    foreach ($f in 'lock.log', 'swap.log', 'cancel', 'install.json', 'busy.pid') { Remove-Item -LiteralPath "$sb\$f" -Force -ErrorAction SilentlyContinue }
    [IO.Compression.ZipFile]::ExtractToDirectory($oldZip, "$sb\Run")
    Remove-Item -LiteralPath "$sb\Run\agentmaster-cli.exe"
    New-Item -ItemType Directory -Path "$sb\Free\Images" | Out-Null
    Set-Content -LiteralPath "$sb\Free\older-build.txt" -Value 'the build before the running one'
    [IO.File]::WriteAllBytes("$sb\Free\TerminalApp.dll", [Text.Encoding]::Unicode.GetBytes('older build 0000000'))
    Set-Content -LiteralPath "$sb\Free\Images\old.png" -Value 'png'
    @{ Name = 'Agentmaster'; InstallLocation = "$sb\Run"; Version = '0.0.1.100' } | ConvertTo-Json | Set-Content -LiteralPath "$sb\appx.json"
    return (Get-Listing "$sb\Free")
}

<#
.SYNOPSIS
    Runs install-build.ps1 once in the sandbox, in a pwsh of its own.
.PARAMETER Name
    The scenario (its log is <Name>.log in the sandbox).
.PARAMETER Hook
    The hook the lock stand-in runs when it grants the lock ('' = none).
.PARAMETER Zip
    The build's zip.
.PARAMETER Sha
    The zip's SHA-256.
.PARAMETER DryRun
    Run with -DryRun.
.PARAMETER SwapRefuses
    Make the swap stand-in refuse before its stop.
.OUTPUTS
    [pscustomobject] with Code (the exit code), Log (the lines), Text (the lines joined), Result (install.json, or $null).
#>
function Invoke-Install([string]$Name, [string]$Hook = '', [string]$Zip = $newZip, [string]$Sha = $newSha, [switch]$DryRun, [switch]$SwapRefuses) {
    $env:AMB_TEST_SANDBOX = $sb
    $env:AMB_TEST_PWSH = $pwshPath
    $env:AMB_TEST_LOCK_HOOK = $(if ($Hook) { Join-Path $sb $Hook } else { '' })
    $env:AMB_TEST_SWAP_REFUSE = $(if ($SwapRefuses) { '1' } else { '' })
    $env:AMB_TEST_NEW_SHORT = $newShort
    $env:AMB_TEST_OLD_SHORT = $oldShort
    $childArgs = @('-NoProfile', '-File', $PSCommandPath, '-Child', '-InstallScript', $installScript, '-Sandbox', $sb, '-ZipPath', $Zip, '-ZipSha', $Sha, '-Commit', $newCommit)
    if ($DryRun) { $childArgs += '-DryRunInstall' }
    $out = & $pwshPath @childArgs 2>&1
    $code = $LASTEXITCODE
    $log = @($out | ForEach-Object { "$_" })
    Set-Content -LiteralPath (Join-Path $sb "$Name.log") -Value $log
    $result = $null
    if (Test-Path -LiteralPath "$sb\install.json") { $result = Get-Content -LiteralPath "$sb\install.json" -Raw | ConvertFrom-Json }
    return [pscustomobject]@{ Code = $code; Log = $log; Text = ($log -join "`n"); Result = $result }
}

<#
.SYNOPSIS
    The index of the first log line matching a pattern, or -1.
.PARAMETER Log
    The lines.
.PARAMETER Pattern
    The regular expression.
.OUTPUTS
    [int]
#>
function Find-Line($Log, [string]$Pattern) {
    for ($i = 0; $i -lt $Log.Count; $i++) { if ($Log[$i] -match $Pattern) { return $i } }
    return -1
}

<#
.SYNOPSIS
    The moved-aside folders of Free in the sandbox.
.OUTPUTS
    [System.IO.DirectoryInfo[]]
#>
function Get-Aside { @(Get-ChildItem -LiteralPath $sb -Directory -Filter 'Free.amb-prev-*') }

try {
    # The mirror, unit by unit: odd entry names against .NET's own extraction. A script without it (a negative control's
    # copy) fails this check and goes on to the scenarios.
    Write-Host 'the zip mirror (Get-ZipLayoutFiles) against .NET''s extraction'
    $hasMirror = $true
    try { Import-ScriptFunctions $installScript 'Get-ZipLayoutFiles', 'Get-RelativeFileSet' }
    catch { $hasMirror = $false; Assert $false "the script defines the zip mirror ($($_.Exception.Message))" }
    if ($hasMirror) {
        $odd = Join-Path $sb 'odd.zip'
        New-TestZip $odd @(
            @{ Name = './'; Bytes = $null }, @{ Name = './a.txt'; Bytes = [byte[]](1) }, @{ Name = './sub/./b.txt'; Bytes = [byte[]](2) }
            @{ Name = 'sub/../c.txt'; Bytes = [byte[]](3) }, @{ Name = 'd\e.txt'; Bytes = [byte[]](4) }, @{ Name = 'f:g.txt'; Bytes = [byte[]](5) }
            @{ Name = 'h*i?.txt'; Bytes = [byte[]](6) }, @{ Name = 'dir/'; Bytes = $null }, @{ Name = 'UPPER/Mixed.TXT'; Bytes = [byte[]](7) }
            @{ Name = 'trailing.txt.'; Bytes = [byte[]](8) }, @{ Name = './{0caa0dad-35be}.scale-100.png'; Bytes = [byte[]](9) }
        )
        $archive = [IO.Compression.ZipFile]::OpenRead($odd)
        try { $mirror = Get-ZipLayoutFiles $archive } finally { $archive.Dispose() }
        [IO.Compression.ZipFile]::ExtractToDirectory($odd, "$sb\odd")
        $disk = Get-RelativeFileSet "$sb\odd"
        $keys = [System.Collections.Generic.HashSet[string]]::new([string[]]@($mirror.Files.Keys), [StringComparer]::OrdinalIgnoreCase)
        Assert ($keys.SetEquals($disk)) ("the mirror names exactly the extracted files ({0} vs {1}: {2})" -f $keys.Count, $disk.Count, ((@($keys) | Sort-Object) -join ', '))
        Assert ($mirror.Outside.Count -eq 0 -and $mirror.Duplicates.Count -eq 0) 'no entry of the odd zip counts as outside or duplicate'
        $archive = [IO.Compression.ZipFile]::OpenRead($badZip)
        try { $badMirror = Get-ZipLayoutFiles $archive } finally { $archive.Dispose() }
        Assert (@($badMirror.Outside) -contains '../evil.txt') 'an entry that would land outside the folder is listed'
        Assert (@($badMirror.Duplicates) -contains './DUP.TXT') 'a second entry for one path (another case) is listed'
        $threw = $false
        try { [IO.Compression.ZipFile]::ExtractToDirectory($badZip, "$sb\bad-extract") } catch { $threw = $true }
        Assert $threw '.NET''s extraction refuses that zip too (what the check refuses first)'
        if ($RealZip) {
            $archive = [IO.Compression.ZipFile]::OpenRead($RealZip)
            try { $realMirror = Get-ZipLayoutFiles $archive } finally { $archive.Dispose() }
            $sw = [Diagnostics.Stopwatch]::StartNew()
            [IO.Compression.ZipFile]::ExtractToDirectory($RealZip, "$sb\real")
            $realDisk = Get-RelativeFileSet "$sb\real"
            $realKeys = [System.Collections.Generic.HashSet[string]]::new([string[]]@($realMirror.Files.Keys), [StringComparer]::OrdinalIgnoreCase)
            Assert ($realKeys.SetEquals($realDisk) -and $realMirror.Outside.Count -eq 0 -and $realMirror.Duplicates.Count -eq 0) ("the real zip: the mirror names exactly the {0} extracted files (extracted in {1:N1} s)" -f $realDisk.Count, $sw.Elapsed.TotalSeconds)
            Remove-Item -LiteralPath "$sb\real" -Recurse -Force
        }
    }

    Write-Host 'a normal install'
    $null = Reset-Sandbox
    $r = Invoke-Install 'normal'
    Assert ($r.Code -eq 0 -and $r.Result.ok) "exit 0, ok ($($r.Code): $($r.Result.message))"
    $lockAt = Find-Line $r.Log 'took the build-launch mutex'
    $unpackAt = Find-Line $r.Log 'extracted \d+ files'
    $checkAt = Find-Line $r.Log 'passed every check'
    Assert ($checkAt -ge 0 -and $lockAt -gt $checkAt -and $unpackAt -gt $lockAt) "checked ($checkAt), then the lock ($lockAt), then unpacked ($unpackAt)"
    Assert ((Get-Content -LiteralPath "$sb\swap.log") -match 'commit=new files=8 marker=False whatif=False') 'the swap was handed the checked build'
    Assert ((Get-Aside).Count -eq 0 -and -not $r.Result.keptAside) 'the older build moved aside was deleted (the folder had not changed)'
    Assert ((Get-Content -LiteralPath "$sb\lock.log") -match '^release') 'the lock was released'

    Write-Host 'a local build into the free folder while the install waited'
    $null = Reset-Sandbox
    $r = Invoke-Install 'local-build' -Hook 'hook-localbuild.ps1'
    Assert ($r.Code -eq 0 -and $r.Result.ok) "exit 0, ok ($($r.Code): $($r.Result.message))"
    Assert ((Get-Content -LiteralPath "$sb\swap.log") -match 'commit=new files=8 marker=False whatif=False') 'the swap was handed the checked build, not the local one'
    $aside = Get-Aside
    Assert ($aside.Count -eq 1 -and (Test-Path -LiteralPath (Join-Path $aside[0].FullName 'local-build.txt'))) 'the local build was moved aside and kept'
    Assert ($aside.Count -eq 1 -and $r.Result.keptAside -eq $aside[0].FullName -and $r.Result.message -match 'kept') "the result names it (keptAside: $($r.Result.keptAside))"
    Assert ((Find-Line $r.Log 'changed since this install began') -ge 0) 'the run says the folder changed while it waited'

    Write-Host 'a dry run'
    $before = Reset-Sandbox
    $r = Invoke-Install 'dry-run' -DryRun
    Assert ($r.Code -eq 0 -and $r.Result.ok -and $r.Result.dryRun) "exit 0, ok ($($r.Code): $($r.Result.message))"
    Assert ((Get-Content -LiteralPath "$sb\swap.log") -match 'commit=new files=8 marker=False whatif=True') 'the swap''s -WhatIf was handed the checked build'
    Assert ((Get-Listing "$sb\Free") -eq $before -and (Get-Aside).Count -eq 0) 'the free folder is back exactly as it was'
    Assert (-not (Test-Path -LiteralPath "$sb\lock.log")) 'a dry run takes no lock'

    Write-Host 'a bad zip'
    $before = Reset-Sandbox
    $r = Invoke-Install 'bad-zip' -Zip $badZip -Sha $badSha
    Assert ($r.Code -eq 1 -and -not $r.Result.ok) "exit 1 ($($r.Code))"
    foreach ($w in 'names AgentmasterDev', 'outside the folder', 'one file twice', 'TerminalApp.dll is missing', 'Nothing was stopped or unpacked') {
        Assert ($r.Result.message -match [regex]::Escape($w)) "the refusal says '$w'"
    }
    Assert ((Get-Listing "$sb\Free") -eq $before -and (Get-Aside).Count -eq 0) 'the free folder was not touched'
    Assert (-not (Test-Path -LiteralPath "$sb\lock.log") -and -not (Test-Path -LiteralPath "$sb\swap.log")) 'no lock taken, no swap run'

    Write-Host 'a cancel while the install waited'
    $before = Reset-Sandbox
    $r = Invoke-Install 'cancel' -Hook 'hook-cancel.ps1'
    Assert ($r.Code -eq 4) "exit 4, cancelled ($($r.Code): $($r.Result.message))"
    Assert ((Get-Listing "$sb\Free") -eq $before -and (Get-Aside).Count -eq 0) 'nothing was unpacked: the free folder was not touched'
    Assert ((Get-Content -LiteralPath "$sb\lock.log") -match '^release' -and -not (Test-Path -LiteralPath "$sb\swap.log")) 'the lock was released, no swap run'

    Write-Host 'a process running from the free folder under the lock'
    $null = Reset-Sandbox
    try {
        $r = Invoke-Install 'busy' -Hook 'hook-busy.ps1'
        Assert ($r.Code -eq 1 -and $r.Result.message -match 'processes run from') "exit 1, refused ($($r.Code): $($r.Result.message))"
        Assert ((Get-Aside).Count -eq 0 -and (Test-Path -LiteralPath "$sb\Free\older-build.txt") -and (Test-Path -LiteralPath "$sb\Free\PING.EXE")) 'nothing was moved'
        Assert ((Get-Content -LiteralPath "$sb\lock.log") -match '^release' -and -not (Test-Path -LiteralPath "$sb\swap.log")) 'the lock was released, no swap run'
    }
    finally {
        if (Test-Path -LiteralPath "$sb\busy.pid") { Stop-Process -Id ([int](Get-Content -LiteralPath "$sb\busy.pid")) -Force -ErrorAction SilentlyContinue }
    }

    Write-Host 'a swap that refuses before its stop, after a local build'
    $null = Reset-Sandbox
    $r = Invoke-Install 'swap-refuses' -Hook 'hook-localbuild.ps1' -SwapRefuses
    Assert ($r.Code -eq 1 -and $r.Result.message -match 'refused before stopping anything') "exit 1 ($($r.Code): $($r.Result.message))"
    Assert ((Get-Content -LiteralPath "$sb\swap.log") -match 'commit=new') 'the swap was handed the checked build'
    Assert ((Get-Aside).Count -eq 0 -and (Test-Path -LiteralPath "$sb\Free\local-build.txt") -and -not (Test-Path -LiteralPath "$sb\Free\AppxManifest.xml")) 'the local build is back in the free folder, the staged build gone'
}
finally {
    foreach ($v in 'AMB_TEST_SANDBOX', 'AMB_TEST_PWSH', 'AMB_TEST_LOCK_HOOK', 'AMB_TEST_SWAP_REFUSE', 'AMB_TEST_NEW_SHORT', 'AMB_TEST_OLD_SHORT') { Remove-Item -LiteralPath "env:$v" -ErrorAction SilentlyContinue }
    if (-not $Keep) { Remove-Item -LiteralPath $sb -Recurse -Force -ErrorAction SilentlyContinue }
    else { Write-Host "kept the sandbox: $sb" }
}
Write-Host ("{0} passed, {1} failed" -f $script:passed, $script:failed)
exit $(if ($script:failed) { 1 } else { 0 })
