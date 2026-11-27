using System.Globalization;
using System.Text.Json;
using Amb.Coordinator.Slots;
using Amb.Coordinator.Sources;
using Amb.Core.Allocation;
using Amb.Core.Json;
using Amb.Core.Model;
using Amb.Core.Protocol;
using Amb.Core.Records;

namespace Amb.Coordinator.Jobs;

/// <summary>
/// Builds a commit in the kept build VM and records the result as a build id (DESIGN.md §2, §5.1, §11): the build MVP.
/// </summary>
/// <remarks>
/// <para><b>The flow:</b> a build that exists (the same commit, configuration, identity and purge) is returned as it
/// is. Otherwise the site's mirror fetches the source repository, the kept VM boots (its overlay over am-build and its
/// data disk D: survive between builds), the guest gets a bundle of what its worktree lacks, checks the commit out,
/// builds it with that commit's own tools\Build-Agentmaster.ps1 into a layout on D:, compiles the commit's engine test
/// harness in the same tree (m5-tests.zip, which `amb test` runs in a fresh VM: <see cref="TestJob"/>), and packages the
/// portable zip, the layout zip and the symbols; the coordinator moves them into the store with their SHA-256 and
/// writes the build's record. The VM then shuts down (its disks stay for the next build).</para>
/// <para><b>Nothing touches K::</b> the mirror only reads the source repository; the VM's disks, the share and the store
/// are all in the site, whose disk lives on Q:.</para>
/// <para><b>One at a time:</b> there is one kept VM, so the scheduler admits one build at a time; a second identical
/// request waits, then finds the first one's build here and returns its id.</para>
/// </remarks>
public sealed class BuildJob : VmJob
{
    /// <summary>The am-build image's PowerShell 7: every build step runs in it.</summary>
    private const string Pwsh = @"C:\Program Files\PowerShell\7\pwsh.exe";

    /// <summary>The share's folder the build steps are staged into (from the coordinator's own copy).</summary>
    private const string StepsShare = "steps";

    /// <summary>The checkout script's exit code for "the bundle needs commits the clone lacks".</summary>
    internal const int CheckoutNeedsFullBundle = 3;

    /// <inheritdoc/>
    public override async Task<JobOutcome> RunAsync(JobContext context, CancellationToken cancel)
    {
        ArgumentNullException.ThrowIfNull(context);
        RequestRecord request = context.Request;
        RequestInputs inputs = request.Inputs;
        string commit = inputs.Commit!, configuration = inputs.Configuration!, identity = inputs.Identity!, purge = inputs.Purge!;
        BuildRecord? existing = FindExisting(context.Store, commit, configuration, identity, purge);
        if (existing is not null)
        {
            // A request only ends from Running (DESIGN.md §12's life): it runs for the instant it takes to answer.
            context.MarkRunning($"build {existing.Id} exists");
            return new JobOutcome(true, $"build {existing.Id} exists: {commit[..9]}, {configuration}, {identity}, purge {purge}",
                BuildId: existing.Id);
        }

        DateTimeOffset fetchStart = context.Clock.GetUtcNow();
        // A pushing site (the worker machine's) fetches nothing: `amb` pushed the commit before it asked.
        context.MarkRunning(context.Options.PushesSource
            ? "checking the site's mirror for the pushed commit"
            : $"fetching {context.Options.SourceRepo} into the site's mirror");
        var mirror = new SourceMirror(context.Options, context.Log);
        string? sdkCommit = await mirror.FetchAsync(commit, cancel).ConfigureAwait(false);
        context.Event("source", FormattableString.Invariant(
            $"mirror has {commit[..9]} (submodule {(sdkCommit is null ? "none" : sdkCommit[..9])}) after {(context.Clock.GetUtcNow() - fetchStart).TotalSeconds:0} s"));
        if (inputs.SnapshotOf is { } snapshotOf)
        {
            // The record will say which history this build belongs to (no branch reaches a snapshot), so the claim must
            // hold: the snapshot's parent is the commit it says it was made on.
            string? parent = await mirror.ParentAsync(commit, cancel).ConfigureAwait(false);
            if (parent != snapshotOf)
            {
                return new JobOutcome(false, $"{commit[..9]} is not a snapshot of {snapshotOf[..9]}: its parent is {parent?[..9] ?? "none"}");
            }
            context.Event("source", $"a snapshot of uncommitted work on {snapshotOf[..9]}");
        }

        VmRecord vm = PrepareVm(context);
        string key = WorktreeKey(configuration, identity);
        SlotLease lease = await StartAndWaitAsync(context, vm.Image, cancel, keptVm: vm.Name, dataDiskGiB: vm.DataDiskGiB)
            .ConfigureAwait(false);
        bool graceful = false;
        try
        {
            CopyTree(context.Options.BuildStepsDir, ShareFile(lease, StepsShare));
            await RunAsync(context, lease, Script("disk", "prepare-disk.ps1", 600, []), cancel).ConfigureAwait(false);

            string worktree = $@"D:\src\{key}";
            string layout = $@"D:\out\{key}\layout";
            // One log per request: the guest agent starts tailing the progress file as the step starts, so a reused name
            // streamed the previous build's last lines (its old "Build OK") and then lost the new file (seen 2026-10-26).
            string log = $@"D:\out\{key}\build-{request.Id}.log";
            await CheckoutAsync(context, lease, mirror, vm, key, commit, sdkCommit, worktree, cancel).ConfigureAwait(false);
            // From here the worktree holds the commit, built or not: the next bundle starts from it.
            vm = SaveVm(context, vm, key, commit, sdkCommit);

            (int maxCpu, int clMpCount) = Parallelism(context.Grant, context.Options.BuildParallelism);
            int buildTimeout = (int)Math.Max(600, request.RunTimeout.TotalSeconds - 1800);
            // A worktree whose last build step never ended may hold truncated outputs: this build purges it.
            string stepPurge = EffectivePurge(vm, key, purge);
            if (stepPurge != purge)
            {
                context.Event("step", $"the last build of {key} was cut off mid-build (its slot was lost or cancelled): purging it first");
            }
            // -BinLog: msbuild's binary log beside the log (<log>.binlog), kept as the build's build.binlog, and in the
            // request's store folder when the build fails (KeepFailedLogs copies <log>*): a failed build's binlog is the
            // one most worth reading.
            GuestStep buildStep = Script("build", "build.ps1", buildTimeout,
                ["-Worktree", worktree, "-Configuration", configuration, "-Identity", identity, "-Purge", stepPurge,
                 "-MaxCpu", maxCpu.ToString(CultureInfo.InvariantCulture),
                 "-ClMpCount", clMpCount.ToString(CultureInfo.InvariantCulture), "-Layout", layout, "-Log", log, "-BinLog"],
                progressFile: log);
            context.Event("step", FormattableString.Invariant(
                $"step build: {configuration}, {identity}, purge {stepPurge}, /m:{maxCpu}, CL_MPCount {clMpCount}, in {context.Grant}"));
            // Listed before the step, taken off after it: a step that never returns (a lost slot, a cancel) leaves the
            // worktree listed, and its next build purges it (VmRecord.Interrupted).
            vm = MarkInterrupted(context, vm, key, on: true);
            // A failing build is a result (its log is kept), not an error of the job: the step is run directly.
            StepResult built = await lease.Session.RunStepAsync(buildStep, SilenceOf(context), cancel).ConfigureAwait(false);
            vm = MarkInterrupted(context, vm, key, on: false);
            context.Event("step", FormattableString.Invariant(
                $"step build: {built.Outcome} ({built.DurationSeconds / 60:0.0} min)"));
            LogTails(context, built);
            string outShare = $@"Z:\out\{request.Id}";
            if (built.ExitCode != 0)
            {
                await RunAsync(context, lease, new GuestStep("keep-log", StepKinds.Run, Command: Pwsh,
                    Args: ["-NoProfile", "-Command",
                           $"New-Item -ItemType Directory -Force '{outShare}' | Out-Null; Copy-Item '{log}*' '{outShare}' -Force"],
                    TimeoutS: 300), cancel).ConfigureAwait(false);
                string kept = KeepFailedLogs(context, lease, request.Id);
                await RunAsync(context, lease, new GuestStep("shutdown", StepKinds.Shutdown), cancel).ConfigureAwait(false);
                graceful = true;
                return new JobOutcome(false, FormattableString.Invariant(
                    $"build failed (exit {built.ExitCode}) after {built.DurationSeconds / 60:0.0} min; its log: {kept}"),
                    built.ExitCode, ResultsPath: $"requests/{request.Id}");
            }

            // The engine's test harness, compiled in the tree the build just made, goes into the share's out folder before
            // the package step, which lists every file there in build.json: `amb test <build id> m5` runs it in a fresh VM
            // and compiles nothing (TestJob). Its outcome is a note on the build's, never a failed build.
            string testsNote = await CompileTestsAsync(context, lease, worktree, outShare, cancel).ConfigureAwait(false);
            await RunAsync(context, lease, Script("package", "package.ps1", 1800,
                ["-Worktree", worktree, "-Configuration", configuration, "-Identity", identity, "-Layout", layout,
                 "-Log", log, "-Out", outShare]), cancel).ConfigureAwait(false);
            context.MarkCollecting("built: keeping its artifacts");
            BuildRecord record = await CollectAsync(context, lease, commit, configuration, identity, purge,
                built.DurationSeconds, cancel).ConfigureAwait(false);
            await RunAsync(context, lease, new GuestStep("shutdown", StepKinds.Shutdown), cancel).ConfigureAwait(false);
            graceful = true;
            ArtifactRef? zip = record.Artifacts.FirstOrDefault(a => a.Kind == "portable-zip");
            return new JobOutcome(true, FormattableString.Invariant(
                $"built {record.Id}: {zip?.Name} ({(zip?.Bytes ?? 0) / 1048576.0:0} MB), {configuration} {identity}, {commit[..9]}, build {built.DurationSeconds / 60:0.0} min; {testsNote}"),
                BuildId: record.Id);
        }
        finally
        {
            // A kept VM is always stopped gracefully (SlotManager.StopAsync): its disks are the next build's.
            await context.Slots.StopAsync(lease, graceful).ConfigureAwait(false);
        }
    }

    /// <summary>The worktree a configuration and identity build in (one per pair: switching between them rebuilds
    /// nothing).</summary>
    /// <param name="configuration">"Release" or "Debug".</param>
    /// <param name="identity">"dev" or "release".</param>
    /// <returns>E.g. "release-dev".</returns>
    internal static string WorktreeKey(string configuration, string identity) =>
        configuration.ToLowerInvariant() + "-" + identity;

    /// <summary>The VM-wide submodule entry that records written before <see cref="SdkKey"/> carry.</summary>
    internal const string LegacySdkKey = "sdk";

    /// <summary>The key under which the VM's record keeps the commit of ONE worktree's submodule clone.</summary>
    /// <param name="worktreeKey">The worktree's key (<see cref="WorktreeKey"/>).</param>
    /// <returns>E.g. "release-dev/sdk".</returns>
    /// <remarks>Per worktree, because each worktree holds its own clone of the submodule (refs\claude-agent-sdk-cpp in
    /// its tree). One VM-wide entry told a new worktree that its clone held the commit already, so no submodule bundle
    /// was sent and its checkout failed in an empty clone (the first Debug build, 2026-10-26).</remarks>
    internal static string SdkKey(string worktreeKey) => worktreeKey + "/sdk";

    /// <summary>The VM record's commits after a checkout of one worktree.</summary>
    /// <param name="commits">The record's commits before it.</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="commit">The commit the worktree holds now.</param>
    /// <param name="sdkCommit">The commit its submodule clone holds now, or null when the commit has no submodule.</param>
    /// <returns>A new map with the worktree's two entries replaced and the <see cref="LegacySdkKey"/> entry gone.</returns>
    /// <exception cref="ArgumentNullException"><paramref name="commits"/> is null.</exception>
    /// <remarks>The legacy entry described one worktree without saying which, so it is dropped rather than moved: that
    /// worktree's next build gets the submodule's whole history once (~0.6 MB). A commit without the submodule drops the
    /// worktree's entry for the same reason: a later commit with it gets the whole submodule history, never a guess.
    /// </remarks>
    internal static Dictionary<string, string> RecordCommits(IReadOnlyDictionary<string, string> commits, string key,
        string commit, string? sdkCommit)
    {
        ArgumentNullException.ThrowIfNull(commits);
        var next = new Dictionary<string, string>(commits, StringComparer.Ordinal) { [key] = commit };
        next.Remove(LegacySdkKey);
        if (sdkCommit is not null)
        {
            next[SdkKey(key)] = sdkCommit;
        }
        else
        {
            next.Remove(SdkKey(key));
        }
        return next;
    }

    /// <summary>The build that a request names, when it exists already.</summary>
    /// <param name="store">The record store.</param>
    /// <param name="commit">The commit.</param>
    /// <param name="configuration">The configuration.</param>
    /// <param name="identity">The identity.</param>
    /// <param name="purge">The purge.</param>
    /// <returns>The newest build of those four (by id), or null.</returns>
    /// <exception cref="IOException">The records could not be read.</exception>
    /// <exception cref="JsonException">A build record is damaged.</exception>
    internal static BuildRecord? FindExisting(RecordStore store, string commit, string configuration, string identity,
        string purge) =>
        store.List("builds")
            .Select(id => store.Read("builds", id, AmbJson.Default.EnvelopeBuildRecord)?.Value)
            .OfType<BuildRecord>()
            .Where(b => b.Source == BuildSource.Built && b.Commit == commit && b.Configuration == configuration
                && b.Identity == identity && b.Purge == purge)
            .OrderByDescending(b => b.CreatedAt)
            .FirstOrDefault();

    /// <summary>Picks msbuild's parallelism for the VM's memory.</summary>
    /// <param name="grant">The slot's grant.</param>
    /// <returns>/m (projects at once) and CL_MPCount (compilers per project).</returns>
    /// <remarks>Native, a Debug build at 3 compilers took 8.7 GB of commit, a Release 7.8 GB, and each compiler that loads
    /// TerminalApp's precompiled header takes 1.8-2.3 GB (DESIGN.md §3.1); Windows itself keeps ~1.5 GB. Up to 4
    /// compilers (2 × 2) below 10 GB, 6 below 14 GB, 9 below 24 GB (homepc's builds, 8-16 GB, stop here); the worker
    /// machine's 16-32 GB build VMs get 12 below 36 GB and 15 above, about 2.3 GB per compiler with Windows' own
    /// share kept. The e2e hand-builds ran /m:2 CL_MPCount 2 on a busy PC. P0.4 measures how long that takes.</remarks>
    internal static (int MaxCpu, int ClMpCount) Parallelism(Resources grant)
    {
        (int maxCpu, int clMp) = grant.MemoryMiB switch
        {
            < 10 * 1024 => (2, 2),
            < 14 * 1024 => (2, 3),
            < 24 * 1024 => (3, 3),
            < 36 * 1024 => (4, 3),
            _ => (5, 3),
        };
        return (Math.Max(1, Math.Min(maxCpu, grant.Vcpus)), clMp);
    }

    /// <summary>Picks msbuild's parallelism: the site's fixed split when it has one, else the memory table above.</summary>
    /// <param name="grant">The slot's grant.</param>
    /// <param name="fixedSplit">The site's AMB_BUILD_PARALLELISM (CoordinatorOptions.BuildParallelism); null = the table.</param>
    /// <returns>/m (projects at once, never more than the grant's vCPUs) and CL_MPCount (compilers per project).</returns>
    /// <remarks>worker2's build VM (80 vCPUs, 96 GB, 2026-11-27) runs 8 × 10: the table's top step, 5 × 3, would leave 65
    /// of its vCPUs idle. The split is the site's promise about its memory (CoordinatorOptions.BuildParallelism).</remarks>
    internal static (int MaxCpu, int ClMpCount) Parallelism(Resources grant, (int MaxCpu, int ClMpCount)? fixedSplit) =>
        fixedSplit is { } split
            ? (Math.Max(1, Math.Min(split.MaxCpu, grant.Vcpus)), split.ClMpCount)
            : Parallelism(grant);

    /// <summary>The tests step's exit code for "this commit's m5 runner cannot compile without running" (one made before
    /// 2026-11-13): the build has no m5 artifact, and nothing failed.</summary>
    internal const int TestsNotInThisCommit = 3;

    /// <summary>Compiles the commit's engine test harness (m5) in the worktree the build just made, leaving m5-tests.zip
    /// and m5-compile.log in the share's out folder, where the package step lists them in build.json and the collect
    /// keeps them as the build's "m5-tests" and "m5-log" artifacts.</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="lease">The slot.</param>
    /// <param name="worktree">The worktree's folder in the guest (built).</param>
    /// <param name="outShare">The share's out folder of the request, as the guest sees it.</param>
    /// <param name="cancel">Cancels the step.</param>
    /// <returns>A note for the build's outcome (<see cref="TestsNote"/>).</returns>
    /// <exception cref="SlotLostException">The guest went silent.</exception>
    /// <exception cref="OperationCanceledException"><paramref name="cancel"/> was cancelled.</exception>
    /// <remarks>The step runs directly, as the build step does: a harness that does not compile is a result (its log is
    /// kept), not a failure of the job, and the build's own artifacts are kept all the same. It costs the build about a
    /// minute of compiling (cl /MP over ~80 files: 36 s on this PC); the time is in the outcome's note.</remarks>
    private static async Task<string> CompileTestsAsync(JobContext context, SlotLease lease, string worktree,
        string outShare, CancellationToken cancel)
    {
        GuestStep step = Script("tests", "tests.ps1", 1800, ["-Worktree", worktree, "-Out", outShare]);
        context.Event("step", "step tests: the m5 harness compiled for `amb test` (tests.ps1)");
        StepResult result = await lease.Session.RunStepAsync(step, SilenceOf(context), cancel).ConfigureAwait(false);
        context.Event("step", FormattableString.Invariant($"step tests: {result.Outcome} ({result.DurationSeconds:0.0} s)"));
        LogTails(context, result);
        return TestsNote(result.ExitCode, result.DurationSeconds);
    }

    /// <summary>The build outcome's note on its tests step.</summary>
    /// <param name="exitCode">tests.ps1's exit code: 0 made, <see cref="TestsNotInThisCommit"/> none in this commit,
    /// anything else failed (-1: the step timed out or was stopped).</param>
    /// <param name="seconds">The step's time.</param>
    /// <returns>E.g. "m5 tests compiled in 0.7 min".</returns>
    internal static string TestsNote(int exitCode, double seconds) => exitCode switch
    {
        0 => FormattableString.Invariant($"m5 tests compiled in {seconds / 60:0.0} min"),
        TestsNotInThisCommit => "no m5 tests (this commit's runner cannot compile without running)",
        _ => FormattableString.Invariant($"the m5 tests did not compile (exit {exitCode}; see m5-compile.log)"),
    };

    /// <summary>One build step: a staged script run with the image's PowerShell 7.</summary>
    /// <param name="id">The step's id.</param>
    /// <param name="script">The script's name in the share's steps folder.</param>
    /// <param name="timeoutS">The step's timeout.</param>
    /// <param name="args">The script's arguments.</param>
    /// <param name="progressFile">A file whose new lines the agent streams as progress, or null.</param>
    /// <returns>The step.</returns>
    private static GuestStep Script(string id, string script, int timeoutS, IReadOnlyList<string> args,
        string? progressFile = null) =>
        new(id, StepKinds.Run, Command: Pwsh,
            Args: ["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", $@"Z:\{StepsShare}\{script}", .. args],
            TimeoutS: timeoutS, ProgressFile: progressFile);

    /// <summary>Gets the commit into the VM's worktree: an incremental bundle when the VM's record names a basis, and
    /// once more with the whole history when the guest says its clone lacks that basis.</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="lease">The slot.</param>
    /// <param name="mirror">The site's mirror.</param>
    /// <param name="vm">The VM's record (its worktrees' commits).</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="commit">The commit.</param>
    /// <param name="sdkCommit">The submodule's pinned commit, or null.</param>
    /// <param name="worktree">The worktree's folder in the guest.</param>
    /// <param name="cancel">Cancels the job.</param>
    /// <returns>A task that ends when the worktree holds the commit.</returns>
    /// <exception cref="StepFailedException">The checkout failed (even with the whole history).</exception>
    /// <exception cref="SlotLostException">The guest went silent.</exception>
    /// <exception cref="InvalidOperationException">A bundle could not be made.</exception>
    /// <exception cref="OperationCanceledException"><paramref name="cancel"/> was cancelled.</exception>
    private static async Task CheckoutAsync(JobContext context, SlotLease lease, SourceMirror mirror, VmRecord vm, string key,
        string commit, string? sdkCommit, string worktree, CancellationToken cancel)
    {
        for (int attempt = 0; ; attempt++)
        {
            bool full = attempt > 0;
            string srcFolder = ShareFile(lease, "src");
            if (Directory.Exists(srcFolder))
            {
                Directory.Delete(srcFolder, recursive: true);
            }
            SourceBundle bundle = await mirror.BundleAsync(context.Request.Id, commit, vm.Commits.GetValueOrDefault(key),
                sdkCommit, vm.Commits.GetValueOrDefault(SdkKey(key)), srcFolder, full, cancel).ConfigureAwait(false);
            context.Event("source", FormattableString.Invariant(
                $"bundle: {bundle.Mode}, {bundle.Bytes / 1048576.0:0.0} MB{(bundle.SdkBundleFile is null ? "" : " with the submodule")}"));
            GuestStep step = Script("checkout", "checkout.ps1", 1800,
                ["-Worktree", worktree, "-Commit", commit,
                 "-Bundle", bundle.BundleFile is null ? "" : $@"Z:\src\{bundle.BundleFile}", "-BundleRef", bundle.Ref,
                 "-SdkCommit", sdkCommit ?? "",
                 "-SdkBundle", bundle.SdkBundleFile is null ? "" : $@"Z:\src\{bundle.SdkBundleFile}", "-SdkRef", bundle.SdkRef]);
            try
            {
                await RunAsync(context, lease, step, cancel).ConfigureAwait(false);
                return;
            }
            catch (StepFailedException ex) when (ex.Result.ExitCode == CheckoutNeedsFullBundle && !full)
            {
                // Expected once: the VM's data disk was made anew since its record's last build; the whole history fixes it.
                context.Event("source", "the VM's clone lacks the bundle's basis: sending the whole history");
            }
        }
    }

    /// <summary>Finds or makes the kept build VM's record; a VM made over another image than today's is discarded.</summary>
    /// <param name="context">The job's context.</param>
    /// <returns>The record to boot.</returns>
    /// <exception cref="InvalidOperationException">The build image does not exist.</exception>
    /// <exception cref="IOException">A record could not be written, or a discarded VM's folder deleted.</exception>
    /// <exception cref="JsonException">The VM's record is damaged.</exception>
    private static VmRecord PrepareVm(JobContext context)
    {
        string image = context.Options.BuildImage;
        string imageDisk = Path.Combine(context.Options.ImagesDir, image, "data.qcow2");
        if (!File.Exists(imageDisk))
        {
            throw new InvalidOperationException($"no build image {image}: make it with `images.py build-image`");
        }
        string stamp = ImageStamp(imageDisk);
        string name = context.Options.BuildVmName;
        string folder = Path.Combine(context.Options.VmsDir, name);
        VmRecord? vm = context.Store.Read("vms", name, AmbJson.Default.EnvelopeVmRecord)?.Value;
        bool usable = vm is not null && vm.Image == image && vm.ImageStamp == stamp
            && File.Exists(Path.Combine(folder, "data.qcow2"));
        if (!usable)
        {
            if (Directory.Exists(folder))
            {
                // Cleanup: an overlay over a changed base reads garbage, and a record without disks names nothing.
                context.Event("slot", $"the build VM {name} was made over another image (or lost its disks): making it anew");
                Directory.Delete(folder, recursive: true);
            }
            var fresh = new VmRecord
            {
                Name = name,
                Image = image,
                ImageStamp = stamp,
                DataDiskGiB = context.Options.BuildDataDiskGiB,
                CreatedAt = context.Clock.GetUtcNow(),
            };
            context.Store.Update<VmRecord>("vms", name, _ => fresh, AmbJson.Default.EnvelopeVmRecord);
            return fresh;
        }
        return vm!;
    }

    /// <summary>The purge a build step runs with: the requested one, or "force" when the worktree's last build step did
    /// not end (<see cref="VmRecord.Interrupted"/>), because a build killed mid-write leaves truncated outputs.</summary>
    /// <param name="vm">The VM's record.</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="requested">The request's purge ("none" or "force").</param>
    /// <returns>The purge to pass to build.ps1.</returns>
    /// <exception cref="ArgumentNullException"><paramref name="vm"/> is null.</exception>
    /// <remarks>The build's record keeps the REQUESTED purge: an identical later request must find this build.</remarks>
    internal static string EffectivePurge(VmRecord vm, string key, string requested)
    {
        ArgumentNullException.ThrowIfNull(vm);
        return vm.Interrupted.Contains(key, StringComparer.Ordinal) ? "force" : requested;
    }

    /// <summary>The VM record's interrupted worktrees with one worktree put on or taken off.</summary>
    /// <param name="interrupted">The list before.</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="on">True as its build step starts; false as soon as the step ends.</param>
    /// <returns>A new list (each key at most once, in the order first listed).</returns>
    /// <exception cref="ArgumentNullException"><paramref name="interrupted"/> is null.</exception>
    internal static IReadOnlyList<string> WithInterrupted(IReadOnlyList<string> interrupted, string key, bool on)
    {
        ArgumentNullException.ThrowIfNull(interrupted);
        List<string> next = [.. interrupted.Where(k => !string.Equals(k, key, StringComparison.Ordinal))];
        if (on)
        {
            next.Add(key);
        }
        return next;
    }

    /// <summary>Puts a worktree on the VM record's interrupted list, or takes it off (<see cref="VmRecord.Interrupted"/>).</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="vm">The VM's record.</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="on">True just before its build step; false as soon as the step ended.</param>
    /// <returns>The updated record.</returns>
    /// <exception cref="IOException">The record could not be written.</exception>
    private static VmRecord MarkInterrupted(JobContext context, VmRecord vm, string key, bool on)
    {
        VmRecord next = vm with { Interrupted = WithInterrupted(vm.Interrupted, key, on) };
        context.Store.Update<VmRecord>("vms", vm.Name, _ => next, AmbJson.Default.EnvelopeVmRecord);
        return next;
    }

    /// <summary>Records what a worktree holds after a checkout.</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="vm">The VM's record.</param>
    /// <param name="key">The worktree's key.</param>
    /// <param name="commit">Its commit.</param>
    /// <param name="sdkCommit">The submodule's commit, or null.</param>
    /// <returns>The updated record.</returns>
    /// <exception cref="IOException">The record could not be written.</exception>
    private static VmRecord SaveVm(JobContext context, VmRecord vm, string key, string commit, string? sdkCommit)
    {
        VmRecord next = vm with { Commits = RecordCommits(vm.Commits, key, commit, sdkCommit), LastUsedAt = context.Clock.GetUtcNow() };
        context.Store.Update<VmRecord>("vms", vm.Name, _ => next, AmbJson.Default.EnvelopeVmRecord);
        return next;
    }

    /// <summary>An image disk's identity: its size and modification time.</summary>
    /// <param name="imageDisk">The image's data.qcow2.</param>
    /// <returns>"&lt;bytes&gt;:&lt;ticks&gt;".</returns>
    internal static string ImageStamp(string imageDisk)
    {
        var info = new FileInfo(imageDisk);
        return string.Create(CultureInfo.InvariantCulture, $"{info.Length}:{info.LastWriteTimeUtc.Ticks}");
    }

    /// <summary>Moves a failed build's logs from the share into the store.</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="lease">The slot.</param>
    /// <param name="requestId">The request.</param>
    /// <returns>Where they are (relative to the store's root).</returns>
    /// <exception cref="IOException">A copy failed.</exception>
    private static string KeepFailedLogs(JobContext context, SlotLease lease, string requestId)
    {
        string from = ShareFile(lease, $"out/{requestId}");
        string to = Path.Combine(context.Options.StoreDir, "requests", requestId);
        Directory.CreateDirectory(to);
        if (Directory.Exists(from))
        {
            foreach (string file in Directory.EnumerateFiles(from))
            {
                File.Copy(file, Path.Combine(to, Path.GetFileName(file)), overwrite: true);
            }
        }
        return $"requests/{requestId}/build.log";
    }

    /// <summary>Moves a build's artifacts from the share into the store and writes its record (taking the next build id
    /// by compare-and-swap, as an import does).</summary>
    /// <param name="context">The job's context.</param>
    /// <param name="lease">The slot.</param>
    /// <param name="commit">The commit.</param>
    /// <param name="configuration">The configuration.</param>
    /// <param name="identity">The identity.</param>
    /// <param name="purge">The purge.</param>
    /// <param name="buildSeconds">The build step's time.</param>
    /// <param name="cancel">Cancels the copies.</param>
    /// <returns>The build's record.</returns>
    /// <exception cref="InvalidOperationException">The package step left no build.json or portable zip.</exception>
    /// <exception cref="IOException">A copy failed.</exception>
    /// <exception cref="RecordConflictException">Five other builds took the next ids meanwhile.</exception>
    private static async Task<BuildRecord> CollectAsync(JobContext context, SlotLease lease, string commit,
        string configuration, string identity, string purge, double buildSeconds, CancellationToken cancel)
    {
        string outDir = ShareFile(lease, $"out/{context.Request.Id}");
        string manifestFile = Path.Combine(outDir, "build.json");
        if (!File.Exists(manifestFile))
        {
            throw new InvalidOperationException("the package step left no build.json");
        }
        string? version = null;
        string? portable = null;
        using (JsonDocument facts = JsonDocument.Parse(await File.ReadAllBytesAsync(manifestFile, cancel).ConfigureAwait(false)))
        {
            if (facts.RootElement.TryGetProperty("version", out JsonElement v))
            {
                version = v.GetString();
            }
            if (facts.RootElement.TryGetProperty("portable", out JsonElement p))
            {
                portable = p.GetString();
            }
        }
        if (portable is null || !File.Exists(Path.Combine(outDir, portable)))
        {
            throw new InvalidOperationException("the package step left no portable zip");
        }
        for (int attempt = 0; ; attempt++)
        {
            DateTimeOffset now = context.Clock.GetUtcNow();
            // The site's own letter: a worker build is w<date>-<n>, so it keeps its id when pulled into homepc's store.
            string buildId = Ids.NextBuildId(DateOnly.FromDateTime(now.UtcDateTime), context.Store.List("builds"),
                context.Options.BuildLetter);
            string target = Path.Combine(context.Options.StoreDir, "builds", buildId);
            Directory.CreateDirectory(target);
            var artifacts = new List<ArtifactRef>();
            foreach (string file in Directory.EnumerateFiles(outDir).Order(StringComparer.Ordinal))
            {
                string name = Path.GetFileName(file);
                (string sha256, long bytes) = await ImportJob.CopyHashedAsync(file, Path.Combine(target, name), cancel)
                    .ConfigureAwait(false);
                artifacts.Add(new ArtifactRef(name, ArtifactKind(name, portable), bytes, sha256, $"builds/{buildId}/{name}"));
            }
            var record = new BuildRecord
            {
                Id = buildId,
                Source = BuildSource.Built,
                CreatedAt = now,
                RequestId = context.Request.Id,
                Commit = commit,
                Configuration = configuration,
                Identity = identity,
                Purge = purge,
                Version = version,
                BuildSeconds = Math.Round(buildSeconds, 1),
                Origin = context.Options.PushesSource ? context.Options.SiteName : context.Options.SourceRepo,
                SnapshotOf = context.Request.Inputs.SnapshotOf,
                Artifacts = artifacts,
            };
            try
            {
                context.Store.Write("builds", buildId, record, 0, AmbJson.Default.EnvelopeBuildRecord);
                return record;
            }
            catch (RecordConflictException) when (attempt < 5)
            {
                // Expected control flow: an import took this id between the listing and the write; the copies go and
                // the next id is tried.
                Directory.Delete(target, recursive: true);
            }
        }
    }

    /// <summary>What a file of a build is, by its name.</summary>
    /// <param name="name">The file's name.</param>
    /// <param name="portable">The portable zip's name (from build.json).</param>
    /// <returns>"portable-zip", "layout-zip", "symbols-zip", "build-log", "build-binlog", "build-json", "m5-tests",
    /// "m5-log" or "file".</returns>
    internal static string ArtifactKind(string name, string portable) => name switch
    {
        _ when name == portable => "portable-zip",
        _ when name.EndsWith("_layout.zip", StringComparison.Ordinal) => "layout-zip",
        _ when name.EndsWith("_symbols.zip", StringComparison.Ordinal) => "symbols-zip",
        "build.log" or "build.log.err" => "build-log",
        // msbuild's binary log (the MSBuild Structured Log Viewer reads it): its own kind, because at tens of MB it is
        // fetched only when wanted, never with the text log.
        "build.binlog" => "build-binlog",
        "build.json" => "build-json",
        // The tests step's (tests.ps1): the compiled engine harness TestJob runs, and the compile's own output.
        TestJob.M5Zip => TestJob.M5ArtifactKind,
        "m5-compile.log" => "m5-log",
        _ => "file",
    };
}
