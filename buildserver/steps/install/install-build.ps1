<#
.SYNOPSIS
    Installs a build server build on one of this PC's Agentmaster instances (dev or production): the Windows side of
    `amb install` (the coordinator's deploy job runs it through WSL's interop).

.DESCRIPTION
    What session 14fdd99b did by hand for dev 0.0.1.36-0.0.1.39 and production 0.8.0.1 (2026-10-26/28), one checked
    step at a time. Nothing is stopped before step 9; a failure before it leaves the instance and its slots exactly as
    they were. Nothing is unpacked into the free folder before the build-launch mutex is held either (step 8), so the
    layout the swap registers is the one checked: the waits (steps 5-6) can last hours, and a build made into the free
    folder meanwhile (a local hot deploy targets exactly that folder) would otherwise be swapped in unchecked. The
    2026-12-03 install unpacked at 18:39:54 and swapped at 19:10:35; the owner's pick of 2026-12-04 closed that window.
      1. The registration: the instance must be a LOOSE registration (an installed MSIX needs the swap's
         -ReplaceInstalledPackage and a rollback bundle: a person's decision, CLAUDE.md "Hot deploy") running from one
         folder of its pair; the build goes into the OTHER one.
     1b. The same build: when the running TerminalApp.dll is the build's, byte for byte, the instance already runs this
         build. Nothing is staged or stopped and the run succeeds (unless -Reinstall): a swap onto it would only
         restart the instance and cut off every running turn.
      2. That folder must not run anything; the zip's SHA-256 must be the store's. The zip stays open, read-only
         (others may read it, none may write, rename or delete it), until step 8 has unpacked it: the bytes hashed and
         checked are the bytes unpacked. The folder's fingerprint (every file's path, size and write time) is taken.
      3. Check, inside the zip (nothing is unpacked yet): every entry lands inside the folder, as .NET's extraction
         resolves it, and no file is named twice; the manifest names the instance's package at a build's 0.0.1.0; the
         key binaries are there; TerminalApp.dll bakes the build's commit (the build-info header stores
         `git rev-parse --short=9 HEAD` as UTF-16LE text); and no DLL or EXE the running layout has is missing (the app
         could not load it).
      4. -DryRun: step 8's stage at once (a dry run waits for no one and takes no lock), the swap's own dry run
         (-WhatIf), then the slot is put back. Ends here.
      5. The requesting session: when -RequestedByPid is one of the instance's sessions, wait until it has not been
         Running for 15 s: its final message must be written before the swap ends its claude.
      6. The other sessions: with -WaitOthersMinutes 0 (the owner's choice of 2026-10-20: "cut off at once") the swap
         does not wait for them; their running turns are named, and the new build's restore wake starts them again.
      7. The build-launch mutex (tools\am-lock.sh, the committed copy the coordinator staged): every build, launch and
         swap on this PC takes it. Under it the registration must still be the one step 1 read.
      8. Stage, under the mutex, right before the swap: the folder must still run nothing; its contents move aside
         (<slot>.amb-prev-<stamp>), the held zip is unpacked into a fresh folder (.NET's extraction, which refuses an
         entry that would land outside it; about 4 s for a release layout), and the files on disk must be exactly the
         zip's. A folder whose fingerprint changed since step 2 held someone's build: it moves aside like any other
         and is KEPT after the install (the result's keptAside), where an unchanged one is deleted once the swap has
         succeeded (the instance's previous folder is the rollback target then).
      9. The swap: tools\Swap-AgentmasterLayout.ps1 (the committed copy), run in this process so its result object
         comes back: stamp, stop the GUI only, drain, register, launch; on any failure after the stop it brings the old
         version back itself and throws. The staged slot is then put back too. From just before its stop until its
         launch it holds the app's profile lock, so a launch meanwhile (a taskbar click: 2026-12-03) exits at the app's
         guard instead of starting the old version and keeping the package in use; it lets the lock go on every way
         out, so this script's watch meets no held profile. Its "rollback: relaunching is not needed: ... already runs"
         line counts as a rollback below, like "rollback: relaunching the ...". A stopped GUI stuck mid-exit makes it
         register with -ForceApplicationShutdown, and a relaunch that does not stay up prints "ROLLBACK FAILED" (exit 3
         here); the "brought back" check below never counts a GUI the swap stopped (2026-11-07: one stuck mid-exit
         was still listed while production was down).
     10. The watch: the new GUI must still run 60 s later; a "Reopen your N previous Agentmaster windows?" dialog (it
         holds the restore until someone answers) and the instance's new trouble lines in hooks.log are reported.
    Every line goes to standard output (the coordinator streams it as the request's progress); the last one is
    "INSTALL {json}", also written to -Result.

.PARAMETER Instance
    "dev" or "production".

.PARAMETER Package
    The instance's package: AgentmasterDev or Agentmaster.

.PARAMETER CliInstance
    The instance's name for agentmaster-cli's --instance: dev or release.

.PARAMETER Slots
    The instance's two layout folders, ';'-separated (one string: `pwsh -File` passes "a,b" as one string, never as an
    array).

.PARAMETER Zip
    The build's layout zip, staged by the coordinator.

.PARAMETER Sha256
    The zip's SHA-256 in the build's manifest.

.PARAMETER BuildId
    The build id (for the log and the lock's label).

.PARAMETER Commit
    The build's commit (a full SHA): TerminalApp.dll must bake its first 9 characters.

.PARAMETER SwapScript
    The staged tools\Swap-AgentmasterLayout.ps1.

.PARAMETER LockScript
    The staged tools\am-lock.sh.

.PARAMETER RequestId
    The coordinator's request (for the lock's label).

.PARAMETER RequestedByPid
    The claude.exe the request came from, or 0.

.PARAMETER WaitOthersMinutes
    How long to wait for the instance's other running sessions; 0 = none.

.PARAMETER OwnWaitMinutes
    How long to wait for the requesting session's turn to end before giving up (nothing changed then).

.PARAMETER WatchSeconds
    How long to watch the new instance after the swap.

.PARAMETER DryRun
    Check, stage (at once: no wait, no lock) and run the swap's -WhatIf, then put the slot back.

.PARAMETER Reinstall
    Install even when the instance already runs this very build (step 1b): to repair a damaged layout or registration.
    Without it such a run changes nothing and succeeds.

.PARAMETER InjectFailureAfterStop
    A test: pass -InjectFailureAfterStop to the swap, which must then roll back.

.PARAMETER Result
    Where the result JSON goes.

.PARAMETER CancelFile
    When this file appears, the script stops at its next safe point (any wait before the swap, the mutex, the end of
    the stage); the swap itself is never interrupted.

.OUTPUTS
    Progress lines, then "INSTALL {json}" (ok, dryRun, phase, the old and new version and folder, the downtime, the
    rollback, the cut-off turns, the watch's findings, keptAside: the free folder's earlier contents when step 8 kept
    them, a message).

.NOTES
    PowerShell 7 (the swap script requires it). Exit codes: 0 installed (or the dry run passed, or the instance already
    runs this build: nothing done, the result's alreadyInstalled is true); 1 refused or failed
    before anything was stopped (the instance and its slots unchanged); 2 the swap failed after the stop and the old
    version came back; 3 the swap failed and its rollback did not finish, or the new instance is not running: look at
    the instance now; 4 cancelled before the swap.
#>
param(
    [Parameter(Mandatory)][ValidateSet('dev', 'production')][string]$Instance,
    [Parameter(Mandatory)][ValidateSet('AgentmasterDev', 'Agentmaster')][string]$Package,
    [Parameter(Mandatory)][ValidateSet('dev', 'release')][string]$CliInstance,
    [Parameter(Mandatory)][string]$Slots,
    [Parameter(Mandatory)][string]$Zip,
    [Parameter(Mandatory)][string]$Sha256,
    [Parameter(Mandatory)][string]$BuildId,
    [Parameter(Mandatory)][string]$Commit,
    [Parameter(Mandatory)][string]$SwapScript,
    [Parameter(Mandatory)][string]$LockScript,
    [Parameter(Mandatory)][string]$RequestId,
    [int]$RequestedByPid = 0,
    [ValidateRange(0, 240)][int]$WaitOthersMinutes = 0,
    [ValidateRange(1, 240)][int]$OwnWaitMinutes = 45,
    [ValidateRange(0, 600)][int]$WatchSeconds = 60,
    [switch]$DryRun,
    [switch]$Reinstall,
    [switch]$InjectFailureAfterStop,
    [Parameter(Mandatory)][string]$Result,
    [Parameter(Mandatory)][string]$CancelFile
)
$ErrorActionPreference = 'Stop'
# A native command's non-zero exit code must never throw here: each native call reads $LASTEXITCODE itself.
$PSNativeCommandUseErrorActionPreference = $false
$gitBash = 'C:\Program Files\Git\bin\bash.exe'
$short = $Commit.Substring(0, [Math]::Min(9, $Commit.Length)).ToLowerInvariant()

# What the result says; filled step by step, written once at the end.
$facts = [ordered]@{
    ok = $false; dryRun = [bool]$DryRun; phase = 'check'; instance = $Instance; package = $Package
    buildId = $BuildId; commit = $Commit; slot = $null
    fromVersion = $null; fromLocation = $null; toVersion = $null; toLocation = $null
    downtimeSeconds = $null; newPid = $null; rolledBack = $false; cutOff = @(); asking = @()
    waitedSeconds = 0; alive = $null; reopenDialog = $false; trouble = @(); swapScript = $SwapScript; message = ''
    alreadyInstalled = $false; keptAside = $null
}
$exitCode = 1
$token = $null
# The staging state, for the put-back (Restore-Slot): the folder the build went into, and where its old contents went.
$script:slot = $null
$script:aside = $null
$script:extracted = $false
# The zip, held open read-only from its hash (step 2) to its unpack (step 8), and the files it holds (step 3).
$script:zipStream = $null
$script:zipArchive = $null
$script:zipFiles = $null
# The free folder's fingerprint when the run began (step 2), and whether step 8 found it changed (its contents are kept).
$script:slotPrint = $null
$script:asideChanged = $false

<#
.SYNOPSIS
    Prints one timestamped progress line.
.PARAMETER Text
    The line.
#>
function Say([string]$Text) { Write-Host ('[{0:HH:mm:ss}] {1}' -f (Get-Date), $Text) }

<#
.SYNOPSIS
    Ends the run: records the phase and message, and leaves through the finally block with an exit code.
.PARAMETER Code
    The exit code (see .NOTES).
.PARAMETER Message
    What happened, for the request's outcome.
#>
function Stop-Run([int]$Code, [string]$Message) {
    $script:exitCode = $Code
    $facts.message = $Message
    Say $Message
    throw [System.OperationCanceledException]::new('stop-run')
}

<#
.SYNOPSIS
    Throws Stop-Run's cancellation when the coordinator asked to cancel (the cancel file exists).
#>
function Test-Cancel {
    if (Test-Path -LiteralPath $CancelFile) { Stop-Run 4 'cancelled before the swap: nothing was stopped' }
}

<#
.SYNOPSIS
    Lists a folder's files as paths relative to it.
.PARAMETER Root
    The folder.
.OUTPUTS
    [System.Collections.Generic.HashSet[string]] the relative paths ('\' separators, case-insensitive).
#>
function Get-RelativeFileSet([string]$Root) {
    $set = [System.Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $prefix = $Root.TrimEnd('\').Length + 1
    foreach ($f in Get-ChildItem -LiteralPath $Root -Recurse -File -Force) { [void]$set.Add($f.FullName.Substring($prefix)) }
    return , $set
}

<#
.SYNOPSIS
    The processes whose executable lies under a folder.
.DESCRIPTION
    Read natively (AmbInstall.ProcessCensus: a Toolhelp snapshot, each process's path and start time), never through
    WMI: a WMI listing has no time limit, and this script lists processes after a failed swap (the "brought back"
    check) and in the watch, where a hung WMI would hang the install; native, a listing takes ~100 ms against WMI's
    ~800 ms (662 processes, 2026-12-04). It is the twin of the swap's AgentmasterSwap.ProcessCensus
    (tools\Swap-AgentmasterLayout.ps1, Get-ProcessCensus): keep the two in step. A namespace of its own, because the
    swap runs in this process (step 9): one shared type would make the swap use whichever copy was compiled first.
    The census names an image with its links resolved (WMI named the path a process was started by), so the folder is
    compared in its spelling and in its final path (FinalPath): a folder reached through a junction still matches.
.PARAMETER Folder
    The folder.
.OUTPUTS
    AmbInstall.ProcessRow objects (ProcessId, ParentProcessId, Name, ExecutablePath, CreationDate, PackageFullName:
    Win32_Process's names), as one array.
.NOTES
    Throws when the type cannot be compiled or the snapshot cannot be taken.
#>
function Get-ProcessUnder([string]$Folder) {
    if (-not ('AmbInstall.ProcessCensus' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;

namespace AmbInstall
{
    /// <summary>One process of a census, under the names Win32_Process gives its fields, plus its package.</summary>
    public sealed class ProcessRow
    {
        /// <summary>The process id.</summary>
        public int ProcessId;
        /// <summary>The id of the process that created it (Windows reuses ids: it may name a newer process).</summary>
        public int ParentProcessId;
        /// <summary>The image's file name (Agentmaster.exe).</summary>
        public string Name;
        /// <summary>The image's full Win32 path; null when the process could not be opened or ended meanwhile.</summary>
        public string ExecutablePath;
        /// <summary>When the process started, in local time; null when it could not be opened.</summary>
        public DateTime? CreationDate;
        /// <summary>The package the process runs as; null for none, or a process that could not be opened.</summary>
        public string PackageFullName;
    }

    /// <summary>A process census without WMI: the twin of the swap's AgentmasterSwap.ProcessCensus (keep in step).</summary>
    public static class ProcessCensus
    {
        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct PROCESSENTRY32W
        {
            public uint dwSize;
            public uint cntUsage;
            public uint th32ProcessID;
            public IntPtr th32DefaultHeapID;
            public uint th32ModuleID;
            public uint cntThreads;
            public uint th32ParentProcessID;
            public int pcPriClassBase;
            public uint dwFlags;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 260)]
            public string szExeFile;
        }

        private const uint TH32CS_SNAPPROCESS = 0x2;
        private const uint PROCESS_QUERY_LIMITED_INFORMATION = 0x1000;
        private const int ERROR_INSUFFICIENT_BUFFER = 122;

        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr CreateToolhelp32Snapshot(uint flags, uint processId);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32FirstW(IntPtr snapshot, ref PROCESSENTRY32W entry);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool Process32NextW(IntPtr snapshot, ref PROCESSENTRY32W entry);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern IntPtr OpenProcess(uint access, bool inherit, uint processId);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool QueryFullProcessImageNameW(IntPtr process, uint flags, StringBuilder name, ref uint size);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool GetProcessTimes(IntPtr process, out long creation, out long exit, out long kernel, out long user);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
        private static extern int GetPackageFullName(IntPtr process, ref uint length, StringBuilder name);
        [DllImport("kernel32.dll")]
        private static extern bool CloseHandle(IntPtr handle);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr security, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern uint GetFinalPathNameByHandleW(IntPtr handle, StringBuilder path, uint size, uint flags);

        /// <summary>A folder's final path (junctions, symbolic links, substituted drives resolved), the way the kernel
        /// names the image of a process started from it: ExecutablePath is that name, not the path the process was
        /// started by (the swap's twin explains the measurement).</summary>
        /// <param name="folder">The folder, as spelled.</param>
        /// <returns>The final path without the \\?\ prefix, or null when the folder cannot be opened.</returns>
        public static string FinalPath(string folder)
        {
            // No access right is needed to read a name; FILE_FLAG_BACKUP_SEMANTICS opens a directory; every share flag.
            IntPtr handle = CreateFileW(folder, 0, 7, IntPtr.Zero, 3 /* OPEN_EXISTING */, 0x02000000, IntPtr.Zero);
            if (handle == new IntPtr(-1)) { return null; }
            try
            {
                var path = new StringBuilder(32768);
                uint length = GetFinalPathNameByHandleW(handle, path, (uint)path.Capacity, 0);
                if (length == 0 || length >= path.Capacity) { return null; }
                string final = path.ToString();
                if (final.StartsWith(@"\\?\UNC\", StringComparison.Ordinal)) { return @"\\" + final.Substring(8); }
                if (final.StartsWith(@"\\?\", StringComparison.Ordinal)) { return final.Substring(4); }
                return final;
            }
            finally { CloseHandle(handle); }
        }

        /// <summary>Takes the census.</summary>
        /// <returns>Every process the snapshot lists; one that cannot be opened keeps its id, parent and name only.</returns>
        /// <exception cref="Win32Exception">The snapshot could not be taken.</exception>
        public static List<ProcessRow> Take()
        {
            var rows = new List<ProcessRow>();
            IntPtr snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snapshot == new IntPtr(-1)) { throw new Win32Exception(); }
            try
            {
                var entry = new PROCESSENTRY32W();
                entry.dwSize = (uint)Marshal.SizeOf(typeof(PROCESSENTRY32W));
                if (!Process32FirstW(snapshot, ref entry)) { return rows; }
                // One buffer for every path: a census allocates no 32K buffer per process.
                var path = new StringBuilder(1024);
                do
                {
                    var row = new ProcessRow
                    {
                        ProcessId = (int)entry.th32ProcessID,
                        ParentProcessId = (int)entry.th32ParentProcessID,
                        Name = entry.szExeFile,
                    };
                    IntPtr process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, entry.th32ProcessID);
                    if (process != IntPtr.Zero)
                    {
                        try { Describe(process, row, path); }
                        finally { CloseHandle(process); }
                    }
                    rows.Add(row);
                } while (Process32NextW(snapshot, ref entry));
            }
            finally { CloseHandle(snapshot); }
            return rows;
        }

        /// <summary>Fills a row's path, start time and package from an open process; what cannot be read stays null.</summary>
        /// <param name="process">A handle with PROCESS_QUERY_LIMITED_INFORMATION.</param>
        /// <param name="row">The row to fill.</param>
        /// <param name="path">The census's reusable path buffer.</param>
        private static void Describe(IntPtr process, ProcessRow row, StringBuilder path)
        {
            path.Clear();
            uint size = (uint)path.Capacity;
            if (QueryFullProcessImageNameW(process, 0, path, ref size)) { row.ExecutablePath = path.ToString(); }
            else if (Marshal.GetLastWin32Error() == ERROR_INSUFFICIENT_BUFFER)
            {
                // A path past 1024 characters (an extended-length one): the longest Windows has.
                var longPath = new StringBuilder(32768);
                size = (uint)longPath.Capacity;
                if (QueryFullProcessImageNameW(process, 0, longPath, ref size)) { row.ExecutablePath = longPath.ToString(); }
            }
            long creation, exit, kernel, user;
            if (GetProcessTimes(process, out creation, out exit, out kernel, out user)) { row.CreationDate = DateTime.FromFileTime(creation); }
            // The length first: a process without a package answers APPMODEL_ERROR_NO_PACKAGE and stays null.
            uint length = 0;
            if (GetPackageFullName(process, ref length, null) == ERROR_INSUFFICIENT_BUFFER && length > 0)
            {
                var name = new StringBuilder((int)length);
                if (GetPackageFullName(process, ref length, name) == 0) { row.PackageFullName = name.ToString(); }
            }
        }
    }
}
'@
    }
    # The folder as spelled and as resolved: the census names an image with its links resolved, so a folder reached
    # through a junction must be compared in that spelling too. Each prefix ends in '\' (...\Release never matches
    # ...\Release-B).
    $prefixes = @($Folder.TrimEnd('\') + '\')
    $final = [AmbInstall.ProcessCensus]::FinalPath($Folder)
    if ($final -and ($final.TrimEnd('\') + '\') -ine $prefixes[0]) { $prefixes += $final.TrimEnd('\') + '\' }
    @([AmbInstall.ProcessCensus]::Take() | Where-Object {
            $path = $_.ExecutablePath
            $path -and @($prefixes | Where-Object { $path.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }).Count
        })
}

<#
.SYNOPSIS
    Puts the staged slot back as it was before this run: the extracted build goes, the moved-aside folder comes back.
.DESCRIPTION
    Used whenever the build did not become the instance's (a failed check, a dry run, a cancel, a swap that rolled
    back). Never throws: a folder that cannot be put back is reported (the instance itself never runs from it).
#>
function Restore-Slot {
    if (-not $script:slot) { return }
    try {
        # Never the folder the instance runs from, whatever this script believes: a swap that registered the build but
        # whose result was lost would otherwise have its live layout deleted here.
        $live = Get-AppxPackage -Name $Package | Select-Object -First 1
        if ($live -and $live.InstallLocation.TrimEnd('\') -ieq $script:slot) {
            Say "NOT putting $($script:slot) back: $Package runs from it now"
            $script:extracted = $false
            return
        }
        $users = @(Get-ProcessUnder $script:slot)
        if ($users.Count) {
            Say ("NOT putting {0} back: processes run from it ({1})" -f $script:slot, (($users | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', '))
            return
        }
        if ($script:extracted -and (Test-Path -LiteralPath $script:slot)) { Remove-Item -LiteralPath $script:slot -Recurse -Force }
        if ($script:aside -and (Test-Path -LiteralPath $script:aside)) {
            Rename-Item -LiteralPath $script:aside -NewName (Split-Path $script:slot -Leaf)
            Say "put $($script:slot) back as it was"
        }
        elseif ($script:extracted) { Say "removed the staged build from $($script:slot)" }
    }
    catch { Say "COULD NOT PUT $($script:slot) BACK ($($_.Exception.Message)); its earlier contents are in $($script:aside)" }
    $script:extracted = $false
}

<#
.SYNOPSIS
    A folder's fingerprint: every file's relative path, size and last write time, hashed.
.DESCRIPTION
    A listing, no file read (a release layout's 289 files in well under a second), and enough to tell that someone
    wrote into the folder: a build rewrites at least the binaries it links, and a copy changes a file's write time.
    Never throws: a folder that cannot be listed gets a fingerprint that matches nothing, so step 8 keeps its contents
    rather than delete what it could not read.
.PARAMETER Folder
    The folder.
.OUTPUTS
    [pscustomobject] with Print (hex SHA-256; 'missing' for a folder that does not exist) and Count (its files; -1 when
    it could not be listed).
#>
function Get-FolderPrint([string]$Folder) {
    try {
        if (-not (Test-Path -LiteralPath $Folder)) { return [pscustomobject]@{ Print = 'missing'; Count = 0 } }
        $prefix = $Folder.TrimEnd('\').Length + 1
        [string[]]$lines = @(Get-ChildItem -LiteralPath $Folder -Recurse -File -Force | ForEach-Object {
                '{0}|{1}|{2}' -f $_.FullName.Substring($prefix).ToLowerInvariant(), $_.Length, $_.LastWriteTimeUtc.Ticks
            })
        # Ordinal, so one listing always hashes the same whatever the culture.
        [Array]::Sort($lines, [StringComparer]::Ordinal)
        $bytes = [Text.Encoding]::UTF8.GetBytes(($lines -join "`n"))
        return [pscustomobject]@{ Print = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)); Count = $lines.Count }
    }
    catch {
        Say "could not list $Folder ($($_.Exception.Message)): its contents count as changed"
        return [pscustomobject]@{ Print = 'unreadable ' + [guid]::NewGuid(); Count = -1 }
    }
}

<#
.SYNOPSIS
    The files a layout zip holds, by the path its extraction will give each one.
.DESCRIPTION
    Works each path out as .NET's extraction does (ZipFileExtensions.ExtractToDirectory: the entry's name with the
    characters Windows forbids in a file name replaced by '_', combined with the folder, then Path.GetFullPath), against
    a stand-in root that is never touched. So step 3 checks exactly the files step 8 writes: the "./" prefix the build
    VM's archiver puts on every entry (seen in b20261104-1's layout zip), '/' or '\' separators and "dir/../" steps
    resolve as the extraction resolves them, and an entry without a file name is a folder (skipped). An entry that
    would land outside the folder, and a second entry for one path (any case), are listed: the extraction refuses both
    (it never overwrites), so step 3 refuses the zip first. Step 8 compares the files on disk with this list after the
    unpack, so anything this mirror got wrong is caught before the swap.
.PARAMETER Archive
    The open zip ([System.IO.Compression.ZipArchive]).
.OUTPUTS
    [pscustomobject] with Files (a case-insensitive Dictionary: the relative path, '\'-separated -> its entry), Outside
    and Duplicates (the offending entries' names).
#>
function Get-ZipLayoutFiles($Archive) {
    # .NET adds the separator to the destination before it combines, and compares with it: so does this.
    $root = 'X:\amb-layout\'
    $files = [System.Collections.Generic.Dictionary[string, System.IO.Compression.ZipArchiveEntry]]::new([StringComparer]::OrdinalIgnoreCase)
    $outside = [System.Collections.Generic.List[string]]::new()
    $duplicates = [System.Collections.Generic.List[string]]::new()
    foreach ($entry in $Archive.Entries) {
        $name = [regex]::Replace($entry.FullName, '[\x00-\x1F"*:<>?|]', '_')
        $full = [IO.Path]::GetFullPath([IO.Path]::Combine($root, $name))
        if (-not $full.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { $outside.Add($entry.FullName); continue }
        if ([IO.Path]::GetFileName($full).Length -eq 0) { continue }
        $relative = $full.Substring($root.Length)
        if ($files.ContainsKey($relative)) { $duplicates.Add($entry.FullName); continue }
        $files.Add($relative, $entry)
    }
    return [pscustomobject]@{ Files = $files; Outside = @($outside); Duplicates = @($duplicates) }
}

<#
.SYNOPSIS
    Reads a zip entry as text.
.PARAMETER Entry
    The entry ([System.IO.Compression.ZipArchiveEntry]).
.PARAMETER Encoding
    The text's encoding; a byte order mark at the start overrides it and is dropped (as Get-Content reads a file).
.OUTPUTS
    [string] the whole text.
#>
function Read-ZipEntryText($Entry, [Text.Encoding]$Encoding) {
    $reader = [IO.StreamReader]::new($Entry.Open(), $Encoding, $true)
    try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
}

<#
.SYNOPSIS
    Lets the held zip go, once it is unpacked or the run ends.
.DESCRIPTION
    Never throws. The archive owns its stream; disposing both is safe (a second Dispose does nothing).
#>
function Close-Zip {
    try {
        if ($script:zipArchive) { $script:zipArchive.Dispose() }
        if ($script:zipStream) { $script:zipStream.Dispose() }
    }
    catch { Say "could not close $Zip ($($_.Exception.Message))" }
    $script:zipArchive = $null
    $script:zipStream = $null
}

<#
.SYNOPSIS
    Stages the build in the free folder: its contents move aside, the held zip is unpacked into a fresh folder, and the
    files on disk must be exactly the zip's.
.DESCRIPTION
    Step 8, under the build-launch mutex right before the swap, and step 4 for a dry run. The put-back state is set
    before anything moves, so Restore-Slot (the caller's catch) undoes a stage that failed halfway: the unpacked files
    go and the moved-aside folder comes back. A folder whose fingerprint differs from step 2's held someone's build (a
    local hot deploy into the free slot while the install waited): that is said, and its moved-aside contents are kept
    after a successful install ($script:asideChanged).
.PARAMETER Target
    The free layout folder.
.NOTES
    Stops the run (Stop-Run 1: nothing stopped, the folder put back) when a process runs from the folder or the
    unpacked files are not the zip's list. Any other failure (a full disk, a file in the folder held open) throws to the
    caller, whose catch reports an unexpected error in phase stage after putting the folder back.
#>
function Invoke-Stage([string]$Target) {
    $busy = @(Get-ProcessUnder $Target)
    if ($busy.Count) { Stop-Run 1 ("processes run from {0}: {1}. Nothing changed." -f $Target, (($busy | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', ')) }
    $print = Get-FolderPrint $Target
    $script:asideChanged = $print.Print -ne $script:slotPrint.Print
    if ($script:asideChanged) {
        Say ("{0} changed since this install began ({1} files then, {2} now): someone built into it; it moves aside and is kept" -f $Target, $script:slotPrint.Count, $print.Count)
    }
    $script:slot = $Target
    if ((Test-Path -LiteralPath $Target) -and (Get-ChildItem -LiteralPath $Target -Force | Select-Object -First 1)) {
        $script:aside = '{0}.amb-prev-{1:yyyyMMdd-HHmmss}' -f $Target, (Get-Date)
        Rename-Item -LiteralPath $Target -NewName (Split-Path $script:aside -Leaf)
        Say "moved the folder's earlier contents aside to $($script:aside)"
    }
    elseif (Test-Path -LiteralPath $Target) { Remove-Item -LiteralPath $Target -Force -Recurse }
    New-Item -ItemType Directory -Path $Target | Out-Null
    $script:extracted = $true
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # The archive step 2 hashed and step 3 checked, never the zip's path again: what lands is what was checked.
    [System.IO.Compression.ZipFileExtensions]::ExtractToDirectory($script:zipArchive, $Target)
    $onDisk = Get-RelativeFileSet $Target
    $notUnpacked = @($script:zipFiles.Keys | Where-Object { -not $onDisk.Contains($_) } | Sort-Object)
    $notListed = @($onDisk | Where-Object { -not $script:zipFiles.ContainsKey($_) } | Sort-Object)
    if ($notUnpacked.Count -or $notListed.Count) {
        Stop-Run 1 ("the unpacked layout is not the zip's list ({0} listed but not on disk: {1}; {2} on disk but not listed: {3}). Nothing was stopped; the folder is put back." -f
            $notUnpacked.Count, (($notUnpacked | Select-Object -First 5) -join ', '), $notListed.Count, (($notListed | Select-Object -First 5) -join ', '))
    }
    Say ("extracted {0} files in {1:N1} s, exactly the zip's list" -f $onDisk.Count, $sw.Elapsed.TotalSeconds)
}

<#
.SYNOPSIS
    Whether the instance already runs this very build: its running TerminalApp.dll is the build's, byte for byte.
.DESCRIPTION
    Every build links TerminalApp.dll anew and bakes its commit into it, so two builds never share it, while the same
    build always does (it comes from the same zip). The bytes are compared, never the baked commit: a local build of a
    dirty tree bakes HEAD's commit too, and such a layout must still be replaced. A different length settles it without
    reading either file. Never throws: anything that cannot be read counts as "not the same build", and the install goes
    on through its own checks (a damaged zip is refused by step 2's SHA-256).
.PARAMETER Running
    The layout folder the instance runs from.
.PARAMETER Zip
    The build's layout zip (the layout at its root).
.OUTPUTS
    [bool] $true only when both files were read and are identical.
#>
function Test-RunsThisBuild([string]$Running, [string]$Zip) {
    $live = Join-Path $Running 'TerminalApp.dll'
    try {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
        try {
            # By the name the extraction gives it, never GetEntry's exact one: the build VM's archiver writes every entry
            # as "./<path>" (seen in b20261104-1's layout zip), and an archive may use '\' and another case.
            $entry = $archive.Entries | Where-Object { (($_.FullName -replace '\\', '/') -replace '^(\./)+', '') -ieq 'TerminalApp.dll' } |
                Select-Object -First 1
            if (-not $entry) {
                Say "the build's zip holds no TerminalApp.dll at its root: not compared with the running layout"
                return $false
            }
            $liveFile = Get-Item -LiteralPath $live -ErrorAction Stop
            if ($entry.Length -ne $liveFile.Length) { return $false }
            $sha = [Security.Cryptography.SHA256]::Create()
            try {
                $buildStream = $entry.Open()
                try { $buildHash = [Convert]::ToHexString($sha.ComputeHash($buildStream)) } finally { $buildStream.Dispose() }
                # The running app maps this DLL as an image: read it while sharing everything, so the loader's hold and
                # the app itself are never disturbed.
                $liveStream = [IO.File]::Open($live, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
                try { $liveHash = [Convert]::ToHexString($sha.ComputeHash($liveStream)) } finally { $liveStream.Dispose() }
            }
            finally { $sha.Dispose() }
            return $buildHash -eq $liveHash
        }
        finally { $archive.Dispose() }
    }
    catch {
        Say "could not compare the running TerminalApp.dll with the build's ($($_.Exception.Message)): installing"
        return $false
    }
}

<#
.SYNOPSIS
    Reads the instance's open sessions through the instance's own console CLI.
.DESCRIPTION
    The agentmaster-cli.exe of the layout the instance runs from, by full path, with --instance (never a bare
    "agentmaster": that name can start a second GUI). Never throws: a failure comes back as Ok = $false, which every
    caller treats as "not known to be at rest".
.PARAMETER Folder
    The layout the instance runs from.
.OUTPUTS
    [pscustomobject] with Ok, Rows (every open session: id, title, pid, derivedState) and Detail.
#>
function Get-Sessions([string]$Folder) {
    $ErrorActionPreference = 'Continue'
    try {
        $cli = Join-Path $Folder 'agentmaster-cli.exe'
        $json = (& $cli sessions --json --instance $CliInstance 2>$null) -join "`n"
        if ($LASTEXITCODE -ne 0 -or -not $json) { return [pscustomobject]@{ Ok = $false; Rows = @(); Detail = "the CLI exited $LASTEXITCODE" } }
        return [pscustomobject]@{ Ok = $true; Rows = @(($json | ConvertFrom-Json).sessions); Detail = '' }
    }
    catch { return [pscustomobject]@{ Ok = $false; Rows = @(); Detail = $_.Exception.Message } }
}

<#
.SYNOPSIS
    Formats session rows as 'id8 "title"'.
.PARAMETER Rows
    The rows.
.OUTPUTS
    [string[]] one entry per row.
#>
function Format-Rows($Rows) { @($Rows | ForEach-Object { '{0} "{1}"' -f "$($_.id)".PadRight(8).Substring(0, 8), $_.title }) }

<#
.SYNOPSIS
    Waits until the chosen sessions have not been Running, continuously, for HoldSec seconds.
.PARAMETER Folder
    The layout the instance runs from (its CLI).
.PARAMETER TimeoutSec
    The longest wait.
.PARAMETER HoldSec
    How long the rest must last.
.PARAMETER SessionPid
    Only the session whose claude has this process id; 0 = every session but -Except's. (Not "-Pid": PowerShell's
    read-only $PID would refuse the parameter.)
.PARAMETER Except
    A process id left out of the "every session" wait (the requesting session, already waited for).
.OUTPUTS
    [pscustomobject] with Ok (the rest held) and Running (the rows still running when the time ran out).
#>
function Wait-AtRest([string]$Folder, [int]$TimeoutSec, [int]$HoldSec, [int]$SessionPid = 0, [int]$Except = 0) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $quietSince = $null
    $last = ''
    $running = @()
    while ($sw.Elapsed.TotalSeconds -lt $TimeoutSec) {
        Test-Cancel
        $s = Get-Sessions $Folder
        if (-not $s.Ok) { $quietSince = $null; $msg = "cannot read the sessions ($($s.Detail)) - waiting" }
        else {
            $running = @($s.Rows | Where-Object { $_.derivedState -eq 'Running' })
            if ($SessionPid) { $running = @($running | Where-Object { $_.pid -eq $SessionPid }) }
            elseif ($Except) { $running = @($running | Where-Object { $_.pid -ne $Except }) }
            if ($running.Count) { $quietSince = $null; $msg = 'waiting for: ' + ((Format-Rows $running) -join ', ') }
            else {
                if (-not $quietSince) { $quietSince = Get-Date }
                if (((Get-Date) - $quietSince).TotalSeconds -ge $HoldSec) { return [pscustomobject]@{ Ok = $true; Running = @() } }
                $msg = 'at rest - holding'
            }
        }
        if ($msg -ne $last) { Say $msg; $last = $msg }
        Start-Sleep -Seconds 3
    }
    return [pscustomobject]@{ Ok = $false; Running = $running }
}

<#
.SYNOPSIS
    The instance's profile folder: the one its package family names in %USERPROFILE%\.agentmaster.profiles, else the
    identity's default (~\.agentmaster-dev for dev, ~\.agentmaster for production).
.OUTPUTS
    [string] the folder.
#>
function Get-ProfileDir {
    $default = Join-Path $env:USERPROFILE $(if ($Package -eq 'AgentmasterDev') { '.agentmaster-dev' } else { '.agentmaster' })
    $map = Join-Path $env:USERPROFILE '.agentmaster.profiles'
    try {
        foreach ($line in Get-Content -LiteralPath $map -ErrorAction Stop) {
            if ($line -match "^$([regex]::Escape($Package))_[a-z0-9]+=(.+)$") { return $Matches[1].Trim() }
        }
    }
    catch { }
    return $default
}

# The process's top-level windows, to see the "Reopen your N previous Agentmaster windows?" TaskDialog (class #32770).
Add-Type -Namespace AmbInstall -Name Win -MemberDefinition @'
[DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, System.IntPtr lp);
public delegate bool EnumProc(System.IntPtr h, System.IntPtr lp);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(System.IntPtr h, out uint pid);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(System.IntPtr h);
[DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(System.IntPtr h, System.Text.StringBuilder s, int n);
'@ -ErrorAction SilentlyContinue

<#
.SYNOPSIS
    Whether a process shows a visible dialog box (window class #32770).
.PARAMETER ProcessId
    The process.
.OUTPUTS
    [bool]; $false when the enumeration fails.
#>
function Test-DialogUp([int]$ProcessId) {
    # Script scope: EnumWindows calls the delegate, and only the script scope is certain to be visible from it.
    $script:dialogSeen = $false
    $script:dialogPid = $ProcessId
    $cb = [AmbInstall.Win+EnumProc] {
        param($h, $lp)
        $owner = 0
        [void][AmbInstall.Win]::GetWindowThreadProcessId($h, [ref]$owner)
        if ($owner -eq $script:dialogPid -and [AmbInstall.Win]::IsWindowVisible($h)) {
            $c = New-Object System.Text.StringBuilder 64
            [void][AmbInstall.Win]::GetClassName($h, $c, 64)
            if ($c.ToString() -eq '#32770') { $script:dialogSeen = $true }
        }
        return $true
    }
    try { [void][AmbInstall.Win]::EnumWindows($cb, [IntPtr]::Zero) } catch { }
    return $script:dialogSeen
}

try {
    Say "install $BuildId ($short) on $Instance ($Package)$(if ($DryRun) { ' - DRY RUN' })$(if ($InjectFailureAfterStop) { ' - with an INJECTED FAILURE after the stop (a test)' })"

    # 1. The registration and the target folder.
    $reg = Get-AppxPackage -Name $Package | Select-Object -First 1
    if (-not $reg) { Stop-Run 1 "$Package is not registered on this PC: its first install is a person's job (CLAUDE.md `"Deploy & run`"). Nothing changed." }
    $running = $reg.InstallLocation.TrimEnd('\')
    $facts.fromVersion = "$($reg.Version)"
    $facts.fromLocation = $running
    Say "$Package now: $($reg.Version) @ $running"
    if ($reg.IsDevelopmentMode -eq $false) {
        Stop-Run 1 "$Package is an INSTALLED package ($($reg.PackageFullName)), not a loose registration: replacing it takes the swap's -ReplaceInstalledPackage and the installed version's bundle, a person's decision (CLAUDE.md `"Hot deploy`"). Nothing changed."
    }
    $pair = @($Slots.Split(';', [StringSplitOptions]::RemoveEmptyEntries) | ForEach-Object { $_.Trim().TrimEnd('\') })
    if ($pair.Count -ne 2) { Stop-Run 1 "expected two layout folders, not '$Slots'. Nothing changed." }
    if (-not ($pair | Where-Object { $_ -ieq $running })) {
        Stop-Run 1 "$Package runs from $running, which is not one of its folders ($($pair -join ', ')): install by hand. Nothing changed."
    }

    # 1b. The instance may run this very build already: a swap onto it would only restart the instance, ending every
    #     claude it hosts and cutting off their running turns, for nothing. 2026-11-04: a session inside production
    #     re-ran its install after every restart (the swap had cut its own turn off, and Claude Code continued the turn),
    #     and production restarted 6 times in 9 hours on one build. Before the stage, so nothing on disk moves either.
    if (Test-RunsThisBuild -Running $running -Zip $Zip) {
        if (-not $Reinstall) {
            $facts.phase = 'already'
            $facts.alreadyInstalled = $true
            $facts.ok = $true
            $exitCode = 0
            $facts.message = "$(if ($DryRun) { 'dry run: ' })$Package already runs $BuildId ($short): its TerminalApp.dll is the build's, byte for byte ($($reg.Version) @ $running). Nothing was stopped; amb install --reinstall installs it again."
            Say $facts.message
            return
        }
        Say "$Package already runs this build: installing it again (-Reinstall)"
    }
    $target = $pair | Where-Object { $_ -ine $running } | Select-Object -First 1
    $facts.slot = $target
    Say "the build goes into $target (the folder $Package does not run from)"

    # 2. The target runs nothing; the zip is the store's, and stays open until it is unpacked (step 8). FileShare.Read:
    #    others may read the zip, none may write, rename or delete it while it is held, so the bytes hashed here are the
    #    bytes step 3 checks and step 8 unpacks, however long the waits between them last. The coordinator deletes its
    #    stage folder (the zip's) only after this script ended.
    $busy = @(Get-ProcessUnder $target)
    if ($busy.Count) { Stop-Run 1 ("processes run from {0}: {1}. Nothing changed." -f $target, (($busy | ForEach-Object { "$($_.Name)#$($_.ProcessId)" }) -join ', ')) }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $script:zipStream = [IO.File]::Open($Zip, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $hash = [Convert]::ToHexString($sha.ComputeHash($script:zipStream)).ToLowerInvariant() } finally { $sha.Dispose() }
    if ($hash -ne $Sha256.ToLowerInvariant()) { Stop-Run 1 "the staged zip's SHA-256 is $hash, not the build's $Sha256. Nothing changed." }
    Say ("layout zip {0} ({1:N1} MB), SHA-256 checked; held open, read-only, until it is unpacked" -f (Split-Path $Zip -Leaf), ($script:zipStream.Length / 1MB))
    $script:zipStream.Position = 0
    $script:zipArchive = [IO.Compression.ZipArchive]::new($script:zipStream, [IO.Compression.ZipArchiveMode]::Read, $false)
    # What the free folder holds now: step 8 compares, and keeps the contents of a folder someone built into meanwhile.
    $script:slotPrint = Get-FolderPrint $target

    # 3. Check the layout inside the zip. Nothing is unpacked before the build-launch mutex (step 8).
    $facts.phase = 'check'
    $fail = @()
    $layout = Get-ZipLayoutFiles $script:zipArchive
    $script:zipFiles = $layout.Files
    if ($layout.Outside.Count) { $fail += "entries would land outside the folder: $(($layout.Outside | Select-Object -First 5) -join ', ')" }
    if ($layout.Duplicates.Count) { $fail += "entries name one file twice: $(($layout.Duplicates | Select-Object -First 5) -join ', ')" }
    $entry = $null
    if (-not $script:zipFiles.TryGetValue('AppxManifest.xml', [ref]$entry)) { $fail += 'AppxManifest.xml is missing (the zip does not hold the layout at its root)' }
    else {
        [xml]$m = Read-ZipEntryText $entry ([Text.Encoding]::UTF8)
        $id = $m.Package.Identity
        Say "manifest: $($id.Name) $($id.Version) ($($id.ProcessorArchitecture))"
        if ($id.Name -ne $Package) { $fail += "the manifest names $($id.Name), not $Package (a $(if ($Package -eq 'Agentmaster') { 'release' } else { 'dev' })-identity build is needed)" }
        if ($id.Version -ne '0.0.1.0') { $fail += "the manifest's version is $($id.Version), not a build's 0.0.1.0" }
    }
    foreach ($k in 'Agentmaster.exe', 'TerminalApp.dll', 'Microsoft.Terminal.Control.dll', 'agentmaster-cli.exe', 'OpenConsole.exe', 'resources.pri') {
        if (-not $script:zipFiles.ContainsKey($k)) { $fail += "$k is missing" }
    }
    if ($script:zipFiles.TryGetValue('TerminalApp.dll', [ref]$entry)) {
        # The whole DLL read as UTF-16LE text: the build-info header stores the commit that way.
        if ((Read-ZipEntryText $entry ([Text.Encoding]::Unicode)).Contains($short)) { Say "TerminalApp.dll bakes $short" }
        else { $fail += "TerminalApp.dll does not bake $short" }
    }
    $newSet = [System.Collections.Generic.HashSet[string]]::new([string[]]@($script:zipFiles.Keys), [StringComparer]::OrdinalIgnoreCase)
    $oldSet = Get-RelativeFileSet $running
    $onlyOld = @($oldSet | Where-Object { -not $newSet.Contains($_) } | Sort-Object)
    $onlyNew = @($newSet | Where-Object { -not $oldSet.Contains($_) } | Sort-Object)
    Say ("compared with {0}: {1} files there, {2} in the build; {3} only in the build, {4} only there" -f $running, $oldSet.Count, $newSet.Count, $onlyNew.Count, $onlyOld.Count)
    $onlyNew | Select-Object -First 10 | ForEach-Object { Say "  only in the build: $_" }
    $onlyOld | Select-Object -First 10 | ForEach-Object { Say "  only in the running layout: $_" }
    $missing = @($onlyOld | Where-Object { $_ -match '\.(dll|exe)$' })
    if ($missing.Count) { $fail += "the build lacks binaries the running layout has: $($missing -join ', ')" }
    if ($fail.Count) { Stop-Run 1 ('the layout failed its checks: ' + ($fail -join '; ') + '. Nothing was stopped or unpacked.') }
    Say "the build's layout passed every check, inside its zip (it is unpacked under the build-launch mutex, right before the swap)"
    Test-Cancel

    # 4. A dry run stages at once (it waits for no one and takes no lock), then ends with the swap's own plan.
    if ($DryRun) {
        $facts.phase = 'stage'
        Invoke-Stage $target
        Close-Zip
        $facts.phase = 'dry-run'
        & $SwapScript -LayoutDir $target -PackageName $Package -WhatIf 6>&1 3>&1 | ForEach-Object { Say "  | $_" }
        # A dry run changes nothing: the staged build goes and the folder's earlier contents come back.
        Restore-Slot
        $exitCode = 0
        $facts.ok = $true
        $facts.message = "dry run: $BuildId would go into $target and $Package would move there from $running"
        Say $facts.message
        return
    }

    # 5. The requesting session's turn must end first (its final message is written before its claude is ended).
    $facts.phase = 'wait'
    $waitClock = [Diagnostics.Stopwatch]::StartNew()
    if ($RequestedByPid) {
        $s = Get-Sessions $running
        $mine = @($s.Rows | Where-Object { $_.pid -eq $RequestedByPid })
        if ($mine.Count) {
            Say ("waiting for session {0} (it asked for this install; claude pid {1}) to end its turn" -f (Format-Rows $mine)[0], $RequestedByPid)
            $own = Wait-AtRest -Folder $running -TimeoutSec ($OwnWaitMinutes * 60) -HoldSec 15 -SessionPid $RequestedByPid
            if (-not $own.Ok) { Stop-Run 1 "the requesting session stayed Running for $OwnWaitMinutes min: not swapped, nothing changed (the folder is put back)." }
            Say 'the requesting session is at rest'
        }
        elseif ($s.Ok) { Say "the requesting claude (pid $RequestedByPid) is not one of $($Instance)'s sessions: no wait for it" }
        else { Say "cannot read $($Instance)'s sessions ($($s.Detail)): no wait for the requesting session" }
    }

    # 6. The other sessions.
    if ($WaitOthersMinutes -gt 0) {
        $all = Wait-AtRest -Folder $running -TimeoutSec ($WaitOthersMinutes * 60) -HoldSec 10 -Except $RequestedByPid
        # @(...) around each call: a function's empty array comes back as $null, which the result would print as null.
        if (-not $all.Ok) { $facts.cutOff = @(Format-Rows $all.Running); Say ('still Running after {0} min - the swap cuts these turns off: {1}' -f $WaitOthersMinutes, ($facts.cutOff -join ', ')) }
    }
    else {
        $s = Get-Sessions $running
        if ($s.Ok) {
            $facts.cutOff = @(Format-Rows @($s.Rows | Where-Object { $_.derivedState -eq 'Running' -and $_.pid -ne $RequestedByPid }))
            $facts.asking = @(Format-Rows @($s.Rows | Where-Object { $_.derivedState -eq 'NeedsApproval' }))
            if ($facts.cutOff.Count) { Say ('the swap cuts these running turns off (no wait: the owner''s choice of 2026-10-20): ' + ($facts.cutOff -join ', ')) }
            else { Say "no other $Instance session is Running ($($s.Rows.Count) open)" }
            if ($facts.asking.Count) { Say ('these wait for an answer; the swap ends their claude too: ' + ($facts.asking -join ', ')) }
        }
        else { Say "cannot read $($Instance)'s sessions ($($s.Detail)): swapping without the list" }
    }
    $facts.waitedSeconds = [math]::Round($waitClock.Elapsed.TotalSeconds, 0)
    Test-Cancel

    # 7. The build-launch mutex.
    $facts.phase = 'lock'
    $lockPosix = '/' + $LockScript.Substring(0, 1).ToLowerInvariant() + $LockScript.Substring(2).Replace('\', '/')
    $label = "amb install $BuildId on $Instance ($RequestId)"
    $out = & $gitBash -c "bash '$lockPosix' acquire --wait 600 --label '$label'" 2>&1
    $lines = @($out | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Stop-Run 1 ("could not take the build-launch mutex within 10 min ({0}). Nothing changed." -f (($lines | Select-Object -Last 2) -join ' ')) }
    $token = ($lines | Where-Object { $_ -notmatch '^\[am-lock\]' } | Select-Object -Last 1).Trim()
    Say 'took the build-launch mutex'
    # The lock can take 10 minutes; a cancel sent meanwhile must still stop this run before anything is stopped.
    Test-Cancel
    # Under the lock, the registration must still be the one checked: a swap by hand meanwhile would make this one wrong.
    $again = Get-AppxPackage -Name $Package | Select-Object -First 1
    if (-not $again -or $again.InstallLocation.TrimEnd('\') -ine $running -or "$($again.Version)" -ne $facts.fromVersion) {
        Stop-Run 1 "$Package changed while this install waited (now $($again.Version) @ $($again.InstallLocation)): not swapped, nothing changed."
    }

    # 8. Stage, under the lock, right before the swap: a build made into the free folder while this install waited (a
    #    rule-keeping build holds this very lock while it writes, so it has ended) moves aside with the rest of the
    #    folder, and the zip checked in step 3 is what lands.
    $facts.phase = 'stage'
    Invoke-Stage $target
    Close-Zip
    Test-Cancel

    # 9. The swap, in this process so its result object comes back; its lines (Write-Host: the information stream) and
    #    warnings are shown and kept. On a failure after the stop it has brought the old version back before throwing.
    $facts.phase = 'swap'
    Say "SWAP START: $Package $($facts.fromVersion) -> $target"
    $swapLines = [System.Collections.Generic.List[string]]::new()
    $swapResult = $null
    $swapArgs = @{ LayoutDir = $target; PackageName = $Package }
    if ($InjectFailureAfterStop) { $swapArgs.InjectFailureAfterStop = $true }
    try {
        & $SwapScript @swapArgs 6>&1 3>&1 | ForEach-Object {
            if ($_ -is [System.Management.Automation.InformationRecord] -or $_ -is [System.Management.Automation.WarningRecord] -or $_ -is [string]) {
                $l = "$_"; $swapLines.Add($l); Write-Host "  | $l"
            }
            elseif ($_.PSObject.Properties['NewLocation']) { $swapResult = $_ }
            else { Write-Host "  | $_" }
        }
    }
    catch {
        $swapError = $_.Exception.Message
        $facts.rolledBack = [bool]($swapLines | Where-Object { $_ -match 'rollback: relaunching|rollback: reinstalled' })
        $rollbackFailed = [bool]($swapLines | Where-Object { $_ -match 'ROLLBACK FAILED|ROLLBACK: the relaunch failed' })
        $stopped = [bool]($swapLines | Where-Object { $_ -match 'stopped\s+GUI pid' })
        $now = Get-AppxPackage -Name $Package | Select-Object -First 1
        # The rollback's relaunch is an AUMID activation: its GUI appears a few seconds later (longer on a busy PC).
        # Never one the swap STOPPED (its "stopped  GUI pid(s) ..." line): a GUI stuck mid-exit stays in the process list
        # (2026-11-07, UI_THREAD.md section 16e) and would read as the old version brought back while production is down.
        # And only one Get-Process can open (a process mid-exit no longer opens).
        $stoppedPids = @($swapLines | ForEach-Object {
                if ($_ -match 'stopped\s+GUI pid\(s\)\s+([\d, ]+)') { $Matches[1] -split '[,\s]+' | Where-Object { $_ } | ForEach-Object { [int]$_ } }
            })
        $up = @()
        $upClock = [Diagnostics.Stopwatch]::StartNew()
        # Only after a stop: a swap that refused before it stopped anything never took the old version down, and that
        # outcome (below) reads no process.
        while ($stopped -and -not $up.Count -and $upClock.Elapsed.TotalSeconds -lt 45) {
            Start-Sleep -Seconds 1
            $up = @(Get-ProcessUnder $running | Where-Object {
                    $_.Name -in 'Agentmaster.exe', 'WindowsTerminal.exe' -and $stoppedPids -notcontains [int]$_.ProcessId -and
                    (Get-Process -Id $_.ProcessId -ErrorAction SilentlyContinue)
                })
        }
        Restore-Slot
        if (-not $stopped) { Stop-Run 1 "the swap refused before stopping anything: $swapError" }
        if ($facts.rolledBack -and -not $rollbackFailed -and $now -and $now.InstallLocation.TrimEnd('\') -ieq $running -and $up.Count) {
            Stop-Run 2 "the swap failed after the stop ($swapError) and brought $Package $($now.Version) back @ $running (pid $($up[0].ProcessId)); the build was not installed"
        }
        Stop-Run 3 "the swap failed after the stop ($swapError) and its rollback did not finish: $Package is $(if ($now) { "$($now.Version) @ $($now.InstallLocation)" } else { 'NOT registered' }), $(if ($up.Count) { 'running' } else { 'NOT running' }). Look at it now (CLAUDE.md `"The swap script`")."
    }
    # Whatever the result says, a build the instance runs from is never put back.
    $now = Get-AppxPackage -Name $Package | Select-Object -First 1
    if ($now -and $now.InstallLocation.TrimEnd('\') -ieq $target) { $script:extracted = $false }
    if (-not $swapResult) { Stop-Run 3 "the swap returned no result ($Package is $($now.Version) @ $($now.InstallLocation)): look at the instance now." }
    $facts.toVersion = "$($swapResult.NewVersion)"
    $facts.toLocation = "$($swapResult.NewLocation)"
    $facts.downtimeSeconds = $swapResult.DowntimeSeconds
    $facts.newPid = $swapResult.NewPid
    $script:extracted = $false   # the build is the instance's now: never put back
    Say ("installed: {0} {1} @ {2}, {3} s down" -f $Package, $facts.toVersion, $facts.toLocation, $facts.downtimeSeconds)

    # The older build moved aside is not needed any more: the instance's previous folder is the rollback target now.
    # Unless the folder changed while this install waited (step 8): then it is someone's build, and it is kept.
    if ($script:aside -and (Test-Path -LiteralPath $script:aside)) {
        if ($script:asideChanged) {
            $facts.keptAside = $script:aside
            Say "kept $($script:aside): $target changed while this install waited, so it holds someone's build; delete it when it is not needed"
        }
        else {
            try { Remove-Item -LiteralPath $script:aside -Recurse -Force; Say "deleted the older build that was in $target" }
            catch { Say "could not delete $($script:aside) ($($_.Exception.Message)); delete it by hand" }
        }
    }

    # 10. The watch: alive, the Reopen dialog, the new trouble lines.
    $facts.phase = 'watch'
    $hooksLog = Join-Path (Get-ProfileDir) 'hooks.log'
    $offset = 0L
    try { $offset = (Get-Item -LiteralPath $hooksLog).Length } catch { }
    $watchClock = [Diagnostics.Stopwatch]::StartNew()
    # The swap waits 60 s for the new GUI; a slower start leaves NewPid 0, so look for it under the new folder first.
    while (-not $swapResult.NewPid -and $watchClock.Elapsed.TotalSeconds -lt [Math]::Max(60, $WatchSeconds)) {
        Start-Sleep -Seconds 2
        $gui = Get-ProcessUnder $target | Where-Object { $_.Name -in 'Agentmaster.exe', 'WindowsTerminal.exe' } | Select-Object -First 1
        if ($gui) { $swapResult.NewPid = [int]$gui.ProcessId; $facts.newPid = $swapResult.NewPid; Say "the new GUI is pid $($gui.ProcessId)" }
    }
    $watchClock.Restart()
    $alive = [bool]$swapResult.NewPid
    while ($alive -and $watchClock.Elapsed.TotalSeconds -lt $WatchSeconds) {
        Start-Sleep -Seconds 2
        $alive = [bool](Get-Process -Id $swapResult.NewPid -ErrorAction SilentlyContinue)
        if (-not $facts.reopenDialog -and $alive -and (Test-DialogUp $swapResult.NewPid)) {
            $facts.reopenDialog = $true
            Say 'a dialog is up (likely "Reopen your N previous Agentmaster windows?"): the restore waits for someone to answer it'
        }
    }
    $facts.alive = $alive
    try {
        $fs = [IO.File]::Open($hooksLog, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
        try {
            # The lines the swap's new instance wrote: from the size before the watch (a log replaced meanwhile is read whole).
            if ($offset -gt $fs.Length) { $offset = 0 }
            $null = $fs.Seek($offset, [IO.SeekOrigin]::Begin)
            $text = (New-Object IO.StreamReader($fs, [Text.Encoding]::UTF8)).ReadToEnd()
        }
        finally { $fs.Dispose() }
        $facts.trouble = @($text -split "`r?`n" | Where-Object {
                ($_ -match '\[exc\]' -and $_ -notmatch 'forensics installed') -or $_ -match '\[wil\]|\[launch-fail\]|\[persist-fail\]|\[startup-hang\]' -or
                ($_ -match '\[ui-stall\]' -and $_ -notmatch 'watchdog armed')
            } | Select-Object -First 10 | ForEach-Object { $_.Substring(0, [Math]::Min(200, $_.Length)) })
    }
    catch { Say "could not read $hooksLog ($($_.Exception.Message))" }
    foreach ($t in $facts.trouble) { Say "  trouble: $t" }
    if (-not $alive) { Stop-Run 3 "installed, but the new $Package (pid $($swapResult.NewPid)) is NOT running $($watchClock.Elapsed.TotalSeconds.ToString('0')) s later: look at it now (crash dumps, the Application log)" }
    $facts.ok = $true
    $exitCode = 0
    $facts.phase = 'done'
    $facts.message = "installed $BuildId ($short) on $($Instance): $Package $($facts.toVersion) @ $($facts.toLocation), $($facts.downtimeSeconds) s down$(if ($facts.reopenDialog) { '; a dialog waits for an answer' })$(if ($facts.trouble.Count) { "; $($facts.trouble.Count) trouble line(s)" })$(if ($facts.keptAside) { "; kept $($facts.keptAside) (the free folder changed while the install waited)" })"
    Say $facts.message
}
catch [System.OperationCanceledException] {
    # Stop-Run: the code and message are set; a run that never got as far as the swap's success puts the slot back.
    Restore-Slot
}
catch {
    $exitCode = if ($facts.phase -in 'swap', 'watch') { 3 } else { 1 }
    $facts.message = "unexpected error in phase $($facts.phase): $($_.Exception.Message)"
    Say $facts.message
    Restore-Slot
}
finally {
    # A run that ended before its stage (a refusal, a cancel, a dry run's error) still holds the zip.
    Close-Zip
    if ($token) {
        $lockPosix = '/' + $LockScript.Substring(0, 1).ToLowerInvariant() + $LockScript.Substring(2).Replace('\', '/')
        & $gitBash -c "bash '$lockPosix' release --token '$token'" *> $null
        Say 'released the build-launch mutex'
    }
    $json = $facts | ConvertTo-Json -Compress -Depth 4
    try { Set-Content -LiteralPath $Result -Value $json -Encoding utf8NoBOM } catch { }
    Write-Host ('INSTALL ' + $json)
    exit $exitCode
}
