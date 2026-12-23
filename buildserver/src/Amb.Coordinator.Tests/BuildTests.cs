using Amb.Coordinator.Jobs;
using Amb.Coordinator.Slots;
using Amb.Coordinator.Sources;
using Amb.Core.Allocation;
using Amb.Core.Json;
using Amb.Core.Model;
using Amb.Core.Records;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Time.Testing;
using Xunit;

namespace Amb.Coordinator.Tests;

/// <summary>The build MVP's rules that need no VM: what a build request may ask, when a build exists already, how much a
/// bundle carries, how parallel a build runs, what each file is, and that a kept VM's disks outlive its slot.</summary>
public sealed class BuildTests : IDisposable
{
    /// <summary>A full commit SHA for the tests.</summary>
    private const string Commit = "6482adbde46949a8ebbd873966516356e9b3e0be";

    /// <summary>The test's own site root under %TEMP%, deleted after it.</summary>
    private readonly string _root = Path.Combine(Path.GetTempPath(), "amb-build-" + Guid.NewGuid().ToString("N"));

    /// <summary>Makes the root.</summary>
    public BuildTests() => Directory.CreateDirectory(_root);

    /// <summary>Deletes the root.</summary>
    public void Dispose() => Directory.Delete(_root, recursive: true);

    /// <summary>A build request gets its defaults and canonical spellings; a ref, a short SHA or an unknown value is
    /// refused.</summary>
    [Fact]
    public void BuildInputsAreCheckedAndCompleted()
    {
        RequestInputs filled = RequestBook.NormalizeBuild(new RequestInputs { Commit = Commit.ToUpperInvariant() });
        Assert.Equal((Commit, "Release", "dev", "none"), (filled.Commit, filled.Configuration, filled.Identity, filled.Purge));
        RequestInputs debug = RequestBook.NormalizeBuild(new RequestInputs
        {
            Commit = Commit, Configuration = "debug", Identity = "RELEASE", Purge = "Force",
        });
        Assert.Equal(("Debug", "release", "force"), (debug.Configuration, debug.Identity, debug.Purge));
        foreach (RequestInputs bad in new[]
        {
            new RequestInputs(),
            new RequestInputs { Commit = "HEAD" },
            new RequestInputs { Commit = Commit[..9] },
            new RequestInputs { Commit = Commit[..39] + "g" },
            new RequestInputs { Commit = Commit, Configuration = "Fast" },
            new RequestInputs { Commit = Commit, Identity = "prod" },
            new RequestInputs { Commit = Commit, Purge = "auto" },
            new RequestInputs { Commit = Commit, SnapshotOf = "HEAD" },
        })
        {
            Assert.Throws<RequestRejectedException>(() => RequestBook.NormalizeBuild(bad));
        }
        // A snapshot names its parent by its full SHA, kept in lower case like the commit.
        Assert.Equal(Commit, RequestBook.NormalizeBuild(new RequestInputs { Commit = Commit, SnapshotOf = Commit.ToUpperInvariant() }).SnapshotOf);
        Assert.Null(RequestBook.NormalizeBuild(new RequestInputs { Commit = Commit }).SnapshotOf);
    }

    /// <summary>An install names an instance every time (production also as "release"), waits for nobody else by default,
    /// and takes only the one injected failure the swap knows.</summary>
    [Fact]
    public void DeployInputsAreCheckedAndCompleted()
    {
        RequestInputs dev = RequestBook.NormalizeDeploy(new RequestInputs { BuildId = "b20261028-3", Instance = "Dev" });
        Assert.Equal(("dev", 0, false, null), (dev.Instance, dev.WaitOthersMinutes, dev.DryRun, dev.InjectFailure));
        // A reinstall is spelled out too: off unless asked, so the same build is left alone by default.
        Assert.False(dev.Reinstall);
        Assert.True(RequestBook.NormalizeDeploy(new RequestInputs { BuildId = "b1", Instance = "production", Reinstall = true }).Reinstall);
        Assert.Equal("production", RequestBook.NormalizeDeploy(new RequestInputs { BuildId = "b1", Instance = "release" }).Instance);
        Assert.Equal("after-stop", RequestBook.NormalizeDeploy(new RequestInputs
        {
            BuildId = "b1", Instance = "dev", InjectFailure = "AFTER-STOP", DryRun = true, WaitOthersMinutes = 5, RequestedByPid = 42,
        }).InjectFailure);
        foreach (RequestInputs bad in new[]
        {
            new RequestInputs { Instance = "dev" },
            new RequestInputs { BuildId = "../x", Instance = "dev" },
            new RequestInputs { BuildId = "b1" },
            new RequestInputs { BuildId = "b1", Instance = "staging" },
            new RequestInputs { BuildId = "b1", Instance = "dev", WaitOthersMinutes = 241 },
            new RequestInputs { BuildId = "b1", Instance = "dev", WaitOthersMinutes = -1 },
            new RequestInputs { BuildId = "b1", Instance = "dev", RequestedByPid = 0 },
            new RequestInputs { BuildId = "b1", Instance = "dev", InjectFailure = "before-stop" },
        })
        {
            Assert.Throws<RequestRejectedException>(() => RequestBook.NormalizeDeploy(bad));
        }
    }

    /// <summary>An install's target follows the instance, and a build it cannot install is refused before anything is
    /// staged: no layout zip (an import), no commit, or the other identity.</summary>
    [Fact]
    public void DeployTargetAndRefusals()
    {
        CoordinatorOptions options = Options();
        DeployJob.InstanceTarget dev = DeployJob.TargetOf("dev", options);
        Assert.Equal(("AgentmasterDev", "dev", "dev"), (dev.Package, dev.CliInstance, dev.Identity));
        Assert.Equal([@"Q:\agentmaster-layouts\Debug", @"Q:\agentmaster-layouts\Debug-B"], dev.Slots);
        DeployJob.InstanceTarget production = DeployJob.TargetOf("production", options);
        Assert.Equal(("Agentmaster", "release", "release"), (production.Package, production.CliInstance, production.Identity));
        Assert.Throws<ArgumentException>(() => DeployJob.TargetOf("staging", options));

        BuildRecord built = Built("b20261028-3", Commit, "Release") with
        {
            Artifacts = [new ArtifactRef("AgentmasterDev_0.0.1.0_x64_layout.zip", "layout-zip", 1, new string('a', 64), "builds/x/y")],
        };
        Assert.Null(DeployJob.Refusal(built, dev));
        Assert.Contains("release-identity", DeployJob.Refusal(built with { Identity = "release" }, dev) ?? "", StringComparison.Ordinal);
        Assert.Contains("--identity release", DeployJob.Refusal(built, production) ?? "", StringComparison.Ordinal);
        Assert.Contains("no layout zip", DeployJob.Refusal(built with { Artifacts = [] }, dev) ?? "", StringComparison.Ordinal);
        Assert.Contains("names no commit", DeployJob.Refusal(built with { Commit = null }, dev) ?? "", StringComparison.Ordinal);
    }

    /// <summary>The Windows side gets its paths as Windows paths, the slot pair as one ';'-separated value (pwsh -File
    /// passes no arrays), and the dry run and the injected failure only when asked.</summary>
    [Fact]
    public void DeployScriptArguments()
    {
        CoordinatorOptions options = Options();
        DeployJob.InstanceTarget dev = DeployJob.TargetOf("dev", options);
        BuildRecord build = Built("b20261028-3", Commit, "Debug");
        var layout = new ArtifactRef("AgentmasterDev_0.0.1.0_x64_layout.zip", "layout-zip", 1, new string('a', 64), "builds/x/y");
        IReadOnlyList<string> args = DeployJob.ScriptArguments(new RequestInputs { Instance = "dev", RequestedByPid = 77 }, dev, build,
            layout, @"Q:\buildserver\install\r1", "r1");
        Assert.Equal(@"Q:\buildserver\install\r1\install-build.ps1", args[args.ToList().IndexOf("-File") + 1]);
        Assert.Equal(@"Q:\agentmaster-layouts\Debug;Q:\agentmaster-layouts\Debug-B", args[args.ToList().IndexOf("-Slots") + 1]);
        Assert.Equal("77", args[args.ToList().IndexOf("-RequestedByPid") + 1]);
        Assert.Equal(Commit, args[args.ToList().IndexOf("-Commit") + 1]);
        Assert.DoesNotContain("-DryRun", args);
        Assert.DoesNotContain("-InjectFailureAfterStop", args);
        Assert.DoesNotContain("-Reinstall", args);
        IReadOnlyList<string> test = DeployJob.ScriptArguments(new RequestInputs { Instance = "dev", DryRun = true, InjectFailure = "after-stop" },
            dev, build, layout, @"Q:\buildserver\install\r2", "r2");
        Assert.Contains("-DryRun", test);
        Assert.Contains("-InjectFailureAfterStop", test);
        Assert.Equal("0", test[test.ToList().IndexOf("-RequestedByPid") + 1]);
        Assert.DoesNotContain("-Reinstall", test);
        // The reinstall reaches the Windows side only when the request asks for it (a normalized "false" stays out).
        Assert.Contains("-Reinstall", DeployJob.ScriptArguments(new RequestInputs { Instance = "dev", Reinstall = true }, dev, build, layout,
            @"Q:\buildserver\install\r3", "r3"));
        Assert.DoesNotContain("-Reinstall", DeployJob.ScriptArguments(new RequestInputs { Instance = "dev", Reinstall = false }, dev, build,
            layout, @"Q:\buildserver\install\r4", "r4"));
    }

    /// <summary>The outcome comes from the script's result; a rollback and a "look now" say so first.</summary>
    [Fact]
    public void DeployOutcomes()
    {
        Assert.Equal((true, "installed it"), DeployJob.Summarize("""{"ok": true, "message": "installed it"}""", 0));
        Assert.Equal((false, "ROLLED BACK: the swap failed"), DeployJob.Summarize("""{"ok": false, "message": "the swap failed"}""", 2));
        Assert.StartsWith("LOOK AT THE INSTANCE NOW: ", DeployJob.Summarize("""{"ok": false, "message": "x"}""", 3).Message, StringComparison.Ordinal);
        Assert.False(DeployJob.Summarize("""{"ok": true, "message": "x"}""", 1).Ok);
        Assert.Equal((false, "the install script exited 1 without a result"), DeployJob.Summarize(null, 1));
        Assert.Contains("unreadable", DeployJob.Summarize("{not json", 1).Message, StringComparison.Ordinal);
        string file = Path.Combine(_root, "install.json");
        Assert.Equal("""{"ok": true}""", DeployJob.ReadResultJson(file, ["x", DeployJob.ResultPrefix + """{"ok": true}"""]));
        File.WriteAllText(file, """{"ok": false}""");
        Assert.Equal("""{"ok": false}""", DeployJob.ReadResultJson(file, ["x"]));
    }

    /// <summary>The settings the deploy tests read (only the slot pairs matter to them).</summary>
    /// <returns>The coordinator's defaults over the test's root.</returns>
    private CoordinatorOptions Options() => CoordinatorOptions.FromEnvironment(name => name == "AMB_ROOT" ? _root : null);

    /// <summary>A built dev-identity build record.</summary>
    /// <param name="id">Its id.</param>
    /// <param name="commit">Its commit.</param>
    /// <param name="configuration">Its configuration.</param>
    /// <returns>The record (no artifacts).</returns>
    private static BuildRecord Built(string id, string commit, string configuration) => new()
    {
        Id = id,
        Source = BuildSource.Built,
        CreatedAt = DateTimeOffset.UnixEpoch,
        RequestId = "r1",
        Commit = commit,
        Configuration = configuration,
        Identity = "dev",
        Purge = "none",
        Artifacts = [],
    };

    /// <summary>A build exists only for the same commit, configuration, identity and purge, and only when the service
    /// built it (an import of the same commit is no build of it); the newest one wins.</summary>
    [Fact]
    public void ExistingBuildIsFoundByItsFourKeys()
    {
        var store = new RecordStore(Path.Combine(_root, "records"));
        BuildRecord Build(string id, string commit, string configuration, string identity, string purge, BuildSource source,
            int minute) => new()
        {
            Id = id, Source = source, CreatedAt = DateTimeOffset.Parse("2026-10-26T10:00:00Z").AddMinutes(minute),
            RequestId = "r1", Commit = commit, Configuration = configuration, Identity = identity, Purge = purge,
            Artifacts = [],
        };
        foreach (BuildRecord b in new[]
        {
            Build("b20261026-1", Commit, "Release", "dev", "none", BuildSource.Imported, 0),
            Build("b20261026-2", Commit, "Release", "dev", "none", BuildSource.Built, 1),
            Build("b20261026-3", Commit, "Release", "dev", "none", BuildSource.Built, 2),
            Build("b20261026-4", Commit, "Debug", "dev", "none", BuildSource.Built, 3),
        })
        {
            store.Write("builds", b.Id, b, 0, AmbJson.Default.EnvelopeBuildRecord);
        }
        Assert.Equal("b20261026-3", BuildJob.FindExisting(store, Commit, "Release", "dev", "none")?.Id);
        Assert.Equal("b20261026-4", BuildJob.FindExisting(store, Commit, "Debug", "dev", "none")?.Id);
        Assert.Null(BuildJob.FindExisting(store, Commit, "Release", "release", "none"));
        Assert.Null(BuildJob.FindExisting(store, Commit, "Release", "dev", "force"));
        Assert.Null(BuildJob.FindExisting(store, new string('a', 40), "Release", "dev", "none"));
    }

    /// <summary>A bundle carries nothing when the VM holds the commit (or a descendant of it: an older commit built after a
    /// newer one), the difference when it holds a basis the mirror knows, and the whole history otherwise.</summary>
    [Fact]
    public void BundleCarriesOnlyWhatTheVmLacks()
    {
        string basis = new('b', 40);
        Assert.Equal(BundleMode.None, SourceMirror.PlanBundle(Commit, Commit, basisInMirror: true, commitReachableFromBasis: true));
        Assert.Equal(BundleMode.None, SourceMirror.PlanBundle(Commit, basis, basisInMirror: true, commitReachableFromBasis: true));
        Assert.Equal(BundleMode.Incremental, SourceMirror.PlanBundle(Commit, basis, basisInMirror: true, commitReachableFromBasis: false));
        Assert.Equal(BundleMode.Full, SourceMirror.PlanBundle(Commit, basis, basisInMirror: false, commitReachableFromBasis: false));
        Assert.Equal(BundleMode.Full, SourceMirror.PlanBundle(Commit, null, basisInMirror: false, commitReachableFromBasis: false));
    }

    /// <summary>The VM's record keeps each worktree's submodule commit apart: a new worktree finds no basis for its own
    /// submodule clone, however many other worktrees hold it (the first Debug build's checkout failed when one VM-wide
    /// entry said its empty clone held the commit), and an older record's VM-wide entry goes at the next checkout.</summary>
    [Fact]
    public void SubmoduleBasisIsPerWorktree()
    {
        string sdk = new('5', 40);
        var legacy = new Dictionary<string, string>(StringComparer.Ordinal) { ["release-dev"] = Commit, [BuildJob.LegacySdkKey] = sdk };
        Dictionary<string, string> afterRelease = BuildJob.RecordCommits(legacy, "release-dev", Commit, sdk);
        Assert.False(afterRelease.ContainsKey(BuildJob.LegacySdkKey));
        Assert.Equal(sdk, afterRelease[BuildJob.SdkKey("release-dev")]);
        Assert.False(afterRelease.ContainsKey(BuildJob.SdkKey("debug-dev")));
        Assert.NotEqual(BuildJob.SdkKey(BuildJob.WorktreeKey("Release", "dev")), BuildJob.SdkKey(BuildJob.WorktreeKey("Debug", "dev")));
        Dictionary<string, string> afterDebug = BuildJob.RecordCommits(afterRelease, "debug-dev", Commit, sdk);
        Assert.Equal(sdk, afterDebug[BuildJob.SdkKey("debug-dev")]);
        Assert.Equal(sdk, afterDebug[BuildJob.SdkKey("release-dev")]);
        Assert.False(BuildJob.RecordCommits(afterDebug, "debug-dev", Commit, sdkCommit: null).ContainsKey(BuildJob.SdkKey("debug-dev")));
    }

    /// <summary>A worktree whose last build step never ended (a lost or cancelled slot) is purged by its next build,
    /// whatever that build asked; only that worktree; and it comes off the list as soon as a step ends. An older record
    /// (no list) purges nothing, and the list round-trips through the record's JSON.</summary>
    [Fact]
    public void InterruptedWorktreeIsPurgedByItsNextBuild()
    {
        var fresh = new VmRecord
        {
            Name = "build-1",
            Image = "am-build",
            ImageStamp = "1:2",
            DataDiskGiB = 256,
            CreatedAt = DateTimeOffset.Parse("2026-11-12T22:41:13Z"),
        };
        Assert.Equal("none", BuildJob.EffectivePurge(fresh, "release-dev", "none"));
        IReadOnlyList<string> started = BuildJob.WithInterrupted(fresh.Interrupted, "release-dev", on: true);
        VmRecord lost = fresh with { Interrupted = BuildJob.WithInterrupted(started, "debug-dev", on: true) };
        Assert.Equal(new[] { "release-dev", "debug-dev" }, lost.Interrupted);
        Assert.Equal("force", BuildJob.EffectivePurge(lost, "release-dev", "none"));
        Assert.Equal("force", BuildJob.EffectivePurge(lost, "release-dev", "force"));
        Assert.Equal("none", BuildJob.EffectivePurge(lost, "release-release", "none"));
        // Listed twice stays once; a finished step takes only its own worktree off.
        Assert.Equal(new[] { "release-dev", "debug-dev" }, BuildJob.WithInterrupted(lost.Interrupted, "debug-dev", on: true));
        Assert.Equal(new[] { "debug-dev" }, BuildJob.WithInterrupted(lost.Interrupted, "release-dev", on: false));
        // The record keeps the list through its JSON; a record written before the list existed reads as none.
        string json = System.Text.Json.JsonSerializer.Serialize(lost, AmbJson.Default.VmRecord);
        VmRecord read = System.Text.Json.JsonSerializer.Deserialize(json, AmbJson.Default.VmRecord)!;
        Assert.Equal(lost.Interrupted, read.Interrupted);
        // The same record as a build before 2026-11-13 wrote it: no "interrupted" member at all.
        System.Text.Json.Nodes.JsonObject node = System.Text.Json.Nodes.JsonNode.Parse(json)!.AsObject();
        Assert.True(node.Remove("interrupted"));
        string older = node.ToJsonString();
        Assert.DoesNotContain("interrupted", older, StringComparison.OrdinalIgnoreCase);
        Assert.Empty(System.Text.Json.JsonSerializer.Deserialize(older, AmbJson.Default.VmRecord)!.Interrupted);
    }

    /// <summary>The build's parallelism grows with the VM's memory and never exceeds its vCPUs.</summary>
    [Fact]
    public void ParallelityFollowsTheMemory()
    {
        Assert.Equal((2, 2), BuildJob.Parallelism(new Resources(Resources.Gib(8), 8, 0)));
        Assert.Equal((2, 3), BuildJob.Parallelism(new Resources(Resources.Gib(12), 8, 0)));
        Assert.Equal((3, 3), BuildJob.Parallelism(new Resources(Resources.Gib(16), 8, 0)));
        Assert.Equal((1, 3), BuildJob.Parallelism(new Resources(Resources.Gib(16), 1, 0)));
    }

    /// <summary>A site's fixed split (AMB_BUILD_PARALLELISM: worker2's 8 × 10 on its 80-vCPU, 96 GB VM) replaces the
    /// memory table; its projects are still capped at the grant's vCPUs; with none, the table decides as before.</summary>
    [Fact]
    public void AFixedSplitOverridesTheTable()
    {
        var worker2Vm = new Resources(Resources.Gib(96), 80, 0);
        Assert.Equal((8, 10), BuildJob.Parallelism(worker2Vm, (8, 10)));
        Assert.Equal((5, 3), BuildJob.Parallelism(worker2Vm, null));
        Assert.Equal((4, 10), BuildJob.Parallelism(new Resources(Resources.Gib(96), 4, 0), (8, 10)));
    }

    /// <summary>Each file of a build is named by its role (what `amb fetch --kind` picks).</summary>
    [Fact]
    public void ArtifactKindsFollowTheNames()
    {
        const string Portable = "AgentmasterDev_0.0.1.0_x64.zip";
        Assert.Equal("portable-zip", BuildJob.ArtifactKind(Portable, Portable));
        Assert.Equal("layout-zip", BuildJob.ArtifactKind("AgentmasterDev_0.0.1.0_x64_layout.zip", Portable));
        Assert.Equal("symbols-zip", BuildJob.ArtifactKind("AgentmasterDev_0.0.1.0_x64_symbols.zip", Portable));
        Assert.Equal("build-log", BuildJob.ArtifactKind("build.log", Portable));
        Assert.Equal("build-log", BuildJob.ArtifactKind("build.log.err", Portable));
        Assert.Equal("build-binlog", BuildJob.ArtifactKind("build.binlog", Portable));
        Assert.Equal("build-json", BuildJob.ArtifactKind("build.json", Portable));
        // The tests step's two files (since 2026-11-13): what `amb test` runs, and its compile's output.
        Assert.Equal("m5-tests", BuildJob.ArtifactKind("m5-tests.zip", Portable));
        Assert.Equal(TestJob.M5ArtifactKind, BuildJob.ArtifactKind(TestJob.M5Zip, Portable));
        Assert.Equal("m5-log", BuildJob.ArtifactKind("m5-compile.log", Portable));
        Assert.Equal("file", BuildJob.ArtifactKind("other.txt", Portable));
        Assert.Equal("release-dev", BuildJob.WorktreeKey("Release", "dev"));
    }

    /// <summary>The build outcome's note on its tests step tells a compiled harness (with its time), a commit whose runner
    /// cannot compile without running (no artifact, nothing failed), and a harness that did not compile apart.</summary>
    [Fact]
    public void TestsStepNotes()
    {
        Assert.Equal("m5 tests compiled in 0.7 min", BuildJob.TestsNote(0, 42));
        Assert.StartsWith("no m5 tests", BuildJob.TestsNote(BuildJob.TestsNotInThisCommit, 1), StringComparison.Ordinal);
        Assert.Equal("the m5 tests did not compile (exit 2; see m5-compile.log)", BuildJob.TestsNote(2, 30));
        Assert.Contains("(exit -1;", BuildJob.TestsNote(-1, 1800), StringComparison.Ordinal);
    }

    /// <summary>A rebuilt image gets another stamp (its kept VMs are then discarded).</summary>
    [Fact]
    public void ImageStampChangesWithTheImage()
    {
        string disk = Path.Combine(_root, "data.qcow2");
        File.WriteAllText(disk, "one");
        File.SetLastWriteTimeUtc(disk, DateTime.Parse("2026-10-26T10:00:00Z").ToUniversalTime());
        string first = BuildJob.ImageStamp(disk);
        File.WriteAllText(disk, "a longer one");
        Assert.NotEqual(first, BuildJob.ImageStamp(disk));
    }

    /// <summary>A kept VM's slot uses the VM's own folder, which outlives the slot (its share does not), and is always
    /// stopped gracefully, even when the job gave up on its guest.</summary>
    /// <returns>A task.</returns>
    [Fact]
    public async Task KeptVmOutlivesItsSlot()
    {
        var clock = new FakeTimeProvider(DateTimeOffset.Parse("2026-10-26T10:00:00Z"));
        string agent = Path.Combine(_root, "amb-guest.exe");
        File.WriteAllText(agent, "a stand-in");
        var options = new CoordinatorOptions
        {
            Root = _root, Listen = "http://127.0.0.1:0", GuestUrl = "http://127.0.0.1:0", SlotDriver = "fake",
            HostFactsCommand = "", GuestAgentPath = agent, DockurImage = "none", IdleExitMinutes = 0, E2eSourceDir = _root,
        };
        var driver = new RecordingDriver();
        var slots = new SlotManager(options, new RecordStore(options.RecordsDir), new GuestBroker(clock), driver, clock,
            NullLogger<SlotManager>.Instance);
        var request = new RequestRecord
        {
            Id = "r1", Kind = RequestKind.Build, State = RequestState.Starting, Inputs = new RequestInputs(),
            CreatedAt = clock.GetUtcNow(), UpdatedAt = clock.GetUtcNow(), WaitTimeout = TimeSpan.FromMinutes(60),
            RunTimeout = TimeSpan.FromMinutes(180),
        };
        SlotLease lease = await slots.StartAsync(request, "am-build", new Resources(Resources.Gib(8), 4, 0),
            CancellationToken.None, keptVm: "build-1", dataDiskGiB: 128);
        Assert.Equal(Path.Combine(options.VmsDir, "build-1"), lease.Spec.SlotDir);
        Assert.True(lease.Spec.Kept);
        Assert.Equal(128, lease.Spec.DataDiskGiB);
        File.WriteAllText(Path.Combine(lease.Spec.SlotDir, "data.qcow2"), "the VM's overlay");
        await slots.StopAsync(lease, graceful: false);
        Assert.Equal([true], driver.StopsGraceful);
        Assert.True(File.Exists(Path.Combine(options.VmsDir, "build-1", "data.qcow2")));
        Assert.False(Directory.Exists(lease.Spec.ExchangeDir));
        Assert.Empty(slots.Active);
        await Assert.ThrowsAsync<ArgumentException>(() => slots.StartAsync(request, "am-build",
            new Resources(Resources.Gib(8), 4, 0), CancellationToken.None, keptVm: "../evil"));
    }

    /// <summary>A slot driver that starts nothing and records how each slot was stopped.</summary>
    private sealed class RecordingDriver : ISlotDriver
    {
        /// <summary>The <c>graceful</c> argument of every stop, in order.</summary>
        public List<bool> StopsGraceful { get; } = [];

        /// <inheritdoc/>
        public string Name => "recording";

        /// <inheritdoc/>
        public bool IsVm => true;

        /// <inheritdoc/>
        public string GuestShareRoot(SlotSpec spec) => spec.ExchangeDir;

        /// <inheritdoc/>
        public Task<string> StartAsync(SlotSpec spec, CancellationToken cancel)
        {
            Directory.CreateDirectory(spec.SlotDir);
            return Task.FromResult("recording-" + spec.SlotId);
        }

        /// <inheritdoc/>
        public Task StopAsync(string handle, bool graceful, CancellationToken cancel)
        {
            lock (StopsGraceful)
            {
                StopsGraceful.Add(graceful);
            }
            return Task.CompletedTask;
        }

        /// <inheritdoc/>
        public Task<bool> IsAliveAsync(string handle, CancellationToken cancel) => Task.FromResult(true);

        /// <inheritdoc/>
        public Task<bool> SetBalloonAsync(string handle, long targetMiB, CancellationToken cancel) => Task.FromResult(false);
    }
}
