#:package Microsoft.Windows.EventTracing.Processing.All@1.12.10
#:property NuGetAudit=false
#:property PublishAot=false

// etlprof: a text CPU profile of ONE process out of a WPR trace (`wpr -start CPU`), symbolized - the hotspot finder for
// Agentmaster's transcript overlay measurements (the trace is recorded in a claude-fleet desktop; this runs on the PC).
//
// Usage:
//   dotnet run etlprof.cs -- <trace.etl> <out-prefix> [--process Agentmaster.exe] [--top-threads 4] [--tid T ...]
//                            [--from S] [--to S] [--sym <symbol path>] [--symcache <dir>] [--ours <dll,dll>]
// Writes:
//   <out-prefix>.report.txt          per-thread totals, then per chosen thread: a 1-s timeline, the hottest functions by
//                                    self time and by inclusive time, the hottest modules, and the innermost frame of OUR
//                                    code under each sample (what of ours the time is spent under, XAML/DWrite included)
//   <out-prefix>.<tid>.folded.txt    the thread's stacks folded (root;...;leaf count), for a flame graph
// Notes / footguns:
//   - Symbols: our PDBs first (the build's symbols folder), then Microsoft's public server through a local cache; only the
//     images the chosen process loaded are symbolized (includedProcesses), so the first run downloads only those PDBs.
//   - Times are seconds from the trace's start; a sample's weight is its real interval (1 ms by default).
//   - Frames[0] is the LEAF (the stack's top); the program checks that the last frame looks like a thread start.

using System.Text;
using Microsoft.Windows.EventTracing;
using Microsoft.Windows.EventTracing.Cpu;
using Microsoft.Windows.EventTracing.Symbols;

var opts = Options.Parse(args);
var outReport = new StringBuilder();
void Say(string line) { Console.WriteLine(line); outReport.AppendLine(line); }

using (ITraceProcessor trace = TraceProcessor.Create(opts.Etl, new TraceProcessorSettings { AllowLostEvents = true }))
{
    var pendingCpu = trace.UseCpuSamplingData();
    var pendingSymbols = trace.UseSymbols();
    trace.Process();

    var symbols = pendingSymbols.Result;
    var started = DateTime.Now;
    await symbols.LoadSymbolsAsync(new SymCachePath(opts.SymCache, Array.Empty<string>()), new RawSymbolPath(opts.SymPath),
                                   null, new[] { opts.ProcessName }, Array.Empty<string>());
    Console.Error.WriteLine($"[etlprof] symbols loaded in {(DateTime.Now - started).TotalSeconds:F1} s");

    // The chosen process's samples (all its threads), with the optional time window.
    var samples = new List<ICpuSample>();
    foreach (var s in pendingCpu.Result.Samples)
    {
        if (s.Process == null || !string.Equals(s.Process.ImageName, opts.ProcessName, StringComparison.OrdinalIgnoreCase))
        {
            continue;
        }
        double t = (double)s.Timestamp.TotalSeconds;
        if (t < opts.From || t > opts.To)
        {
            continue;
        }
        samples.Add(s);
    }
    Say($"trace {Path.GetFileName(opts.Etl)}  process {opts.ProcessName}  samples {samples.Count:N0}  window {opts.From:F1}..{(opts.To == double.MaxValue ? "end" : opts.To.ToString("F1"))} s");
    if (samples.Count == 0)
    {
        File.WriteAllText(opts.OutPrefix + ".report.txt", outReport.ToString());
        return;
    }

    // --- per thread -------------------------------------------------------------------------------------------------
    var byThread = samples.GroupBy(s => s.Thread?.Id ?? -1)
                          .Select(g => new { Tid = g.Key, Ms = g.Sum(s => WeightMs(s)), First = g.Min(s => (double)s.Timestamp.TotalSeconds), Last = g.Max(s => (double)s.Timestamp.TotalSeconds), Samples = g.ToList() })
                          .OrderByDescending(x => x.Ms).ToList();
    double totalMs = byThread.Sum(x => x.Ms);
    Say($"process CPU in window: {totalMs:N0} ms over {byThread.Count} threads");
    Say("  tid      cpu-ms   share   first-s   last-s   start / hottest self");
    foreach (var t in byThread.Take(15))
    {
        var start = t.Samples[0].Thread?.StartFrame;
        string startName = start is { HasValue: true } sf ? FrameName(sf) : "?";
        string hot = t.Samples.GroupBy(s => LeafName(s)).OrderByDescending(g => g.Sum(WeightMs)).First().Key;
        Say($"  {t.Tid,-7} {t.Ms,8:N0}  {100 * t.Ms / totalMs,5:F1}%  {t.First,8:F2} {t.Last,8:F2}   {Trim(startName, 60)} | {Trim(hot, 70)}");
    }

    var chosen = opts.Tids.Count > 0 ? byThread.Where(t => opts.Tids.Contains(t.Tid)).ToList()
                                     : byThread.Take(opts.TopThreads).ToList();
    foreach (var t in chosen)
    {
        Say("");
        Say(new string('=', 120));
        Say($"THREAD {t.Tid}: {t.Ms:N0} ms of CPU, {t.First:F2} .. {t.Last:F2} s");
        Say(new string('=', 120));

        // Sanity: the stack order (Frames[0] = leaf, last = thread start).
        var sample0 = t.Samples.FirstOrDefault(s => s.Stack != null && s.Stack.Frames.Count > 3);
        if (sample0 != null)
        {
            var fr = sample0.Stack.Frames;
            Say($"stack order check: frames[0]={Trim(FrameName(fr[0]), 60)}  frames[last]={Trim(FrameName(fr[fr.Count - 1]), 60)}");
        }

        // Timeline: CPU ms per second of the trace.
        int t0 = (int)Math.Floor(t.First), t1 = (int)Math.Floor(t.Last);
        var perSecond = new double[t1 - t0 + 1];
        foreach (var s in t.Samples) perSecond[(int)Math.Floor((double)s.Timestamp.TotalSeconds) - t0] += WeightMs(s);
        Say("timeline (CPU ms in each second from " + t0 + " s):");
        var row = new StringBuilder();
        for (int i = 0; i < perSecond.Length; i++)
        {
            row.Append($"{perSecond[i],5:F0}");
            if ((i + 1) % 20 == 0) { Say("  " + row); row.Clear(); }
        }
        if (row.Length > 0) Say("  " + row);

        // Self (exclusive) time by function.
        Table("SELF time by function", t.Samples.GroupBy(LeafName).Select(g => (g.Key, g.Sum(WeightMs))), t.Ms, opts.Rows);

        // Inclusive time by function (each function once per sample, recursion counted once).
        var incl = new Dictionary<string, double>();
        var inclModule = new Dictionary<string, double>();
        var ours = new Dictionary<string, double>();
        var oursOuter = new Dictionary<string, double>();
        var folded = new Dictionary<string, double>();
        foreach (var s in t.Samples)
        {
            double w = WeightMs(s);
            var frames = s.Stack?.Frames;
            if (frames == null || frames.Count == 0)
            {
                Add(incl, "(no stack)", w);
                continue;
            }
            var seen = new HashSet<string>();
            var seenModule = new HashSet<string>();
            string? innermostOurs = null;
            string? outermostOurs = null;
            var path = new List<string>(frames.Count);
            for (int i = 0; i < frames.Count; i++)
            {
                string name = FrameName(frames[i]);
                if (seen.Add(name)) Add(incl, name, w);
                string module = ModuleName(frames[i]);
                if (seenModule.Add(module)) Add(inclModule, module, w);
                if (opts.IsOurs(module))
                {
                    innermostOurs ??= name;
                    outermostOurs = name;
                }
                path.Add(name);
            }
            Add(ours, innermostOurs ?? "(no frame of ours)", w);
            // The OUTERMOST of ours that is not plumbing (dispatcher lambdas, operator(), WinRT invoke thunks): the entry point.
            Add(oursOuter, outermostOurs ?? "(no frame of ours)", w);
            path.Reverse();
            Add(folded, string.Join(";", path.Select(p => p.Replace(';', ','))), w);
        }
        Table("INCLUSIVE time by function", incl.Select(kv => (kv.Key, kv.Value)), t.Ms, opts.Rows + 20);
        Table("INCLUSIVE time by module", inclModule.Select(kv => (kv.Key, kv.Value)), t.Ms, 25);
        Table("INNERMOST frame of ours (what of ours the time is spent under)", ours.Select(kv => (kv.Key, kv.Value)), t.Ms, opts.Rows);

        // Each --focus function: when it ran (its CPU ms per second, to see a cost GROW with the work done so far) and what
        // it spends its time in (the chains of the next frames below it, leafward).
        foreach (var focus in opts.Focus)
        {
            var focusPerSecond = new double[perSecond.Length];
            var callees = new Dictionary<string, double>();
            double focusMs = 0;
            foreach (var s in t.Samples)
            {
                var frames = s.Stack?.Frames;
                if (frames == null)
                {
                    continue;
                }
                // The OUTERMOST frame matching the focus (recursion counted once), so its callee chain starts right below it.
                int at = -1;
                for (int i = frames.Count - 1; i >= 0; i--)
                {
                    if (FrameName(frames[i]).Contains(focus, StringComparison.Ordinal))
                    {
                        at = i;
                        break;
                    }
                }
                if (at < 0)
                {
                    continue;
                }
                double w = WeightMs(s);
                focusMs += w;
                focusPerSecond[(int)Math.Floor((double)s.Timestamp.TotalSeconds) - t0] += w;
                var chain = new List<string>();
                for (int i = at - 1; i >= 0 && chain.Count < opts.FocusDepth; i--)
                {
                    chain.Add(ShortName(FrameName(frames[i])));
                }
                Add(callees, chain.Count == 0 ? "(self)" : string.Join("  >  ", chain), w);
            }
            Say("");
            Say($"--- FOCUS '{focus}': {focusMs:N0} ms ({100 * focusMs / t.Ms:F1}% of the thread); CPU ms in each second from {t0} s:");
            var focusRow = new StringBuilder();
            for (int i = 0; i < focusPerSecond.Length; i++)
            {
                focusRow.Append($"{focusPerSecond[i],5:F0}");
                if ((i + 1) % 20 == 0) { Say("  " + focusRow); focusRow.Clear(); }
            }
            if (focusRow.Length > 0) Say("  " + focusRow);
            Table($"callee chains below '{focus}' ({opts.FocusDepth} frames)", callees.Select(kv => (kv.Key, kv.Value)), t.Ms, 25);
        }
        File.WriteAllLines($"{opts.OutPrefix}.{t.Tid}.folded.txt",
                           folded.OrderByDescending(kv => kv.Value).Select(kv => $"{kv.Key} {Math.Round(kv.Value)}"));
    }
}
File.WriteAllText(opts.OutPrefix + ".report.txt", outReport.ToString());

/// <summary>Prints one ranked table: a title line, then the heaviest rows with their milliseconds and their share.</summary>
/// <param name="title">The table's heading.</param>
/// <param name="rows">Name / milliseconds pairs, in any order.</param>
/// <param name="total">The thread's CPU milliseconds the shares are of.</param>
/// <param name="count">How many rows to print (the heaviest first).</param>
void Table(string title, IEnumerable<(string Name, double Ms)> rows, double total, int count)
{
    Say("");
    Say($"--- {title}");
    foreach (var r in rows.OrderByDescending(r => r.Ms).Take(count))
    {
        Say($"  {r.Ms,8:N0} ms {100 * r.Ms / total,5:F1}%  {Trim(r.Name, 150)}");
    }
}

/// <summary>Adds w to map[key] (a missing key starts at 0).</summary>
/// <param name="map">The running totals.</param>
/// <param name="key">The row.</param>
/// <param name="w">Milliseconds to add.</param>
static void Add(Dictionary<string, double> map, string key, double w) => map[key] = map.TryGetValue(key, out var v) ? v + w : w;

/// <summary>A sample's weight in milliseconds: its real interval (1 ms at WPR's default profile rate).</summary>
/// <param name="s">The sample.</param>
/// <returns>Milliseconds.</returns>
static double WeightMs(ICpuSample s) => (double)s.Weight.TotalMilliseconds;

/// <summary>Cuts a name to max characters with an ellipsis, so a templated C++ name keeps the table readable.</summary>
/// <param name="s">The text.</param>
/// <param name="max">The longest result (at least 2).</param>
/// <returns>The text, or its first max - 1 characters and "…".</returns>
static string Trim(string s, int max) => s.Length <= max ? s : s.Substring(0, max - 1) + "…";

/// <summary>The frame's module file name, "?" when the address lies in no known image (JIT code, a torn stack).</summary>
/// <param name="f">The frame.</param>
/// <returns>The module name.</returns>
static string ModuleName(StackFrame f) => f.Image?.FileName ?? "?";

/// <summary>A frame name without its module, cut to 70 characters, for the one-line callee chains.</summary>
/// <param name="name">A FrameName result ("module!function").</param>
/// <returns>The function part, cut.</returns>
static string ShortName(string name)
{
    int bang = name.IndexOf('!');
    string fn = bang >= 0 ? name.Substring(bang + 1) : name;
    return fn.Length <= 70 ? fn : fn.Substring(0, 69) + "…";
}

/// <summary>
/// "module!function" for a frame; an unresolved symbol (no PDB, a stripped or JIT address) reads "module!?", so an
/// unsymbolized module's time still adds up under its own name instead of vanishing.
/// </summary>
/// <param name="f">The frame.</param>
/// <returns>The name; never throws (a symbol lookup that throws counts as unresolved).</returns>
static string FrameName(StackFrame f)
{
    string module = f.Image?.FileName ?? "?";
    string? fn = null;
    // A symbol lookup on a torn frame can throw inside TraceProcessing: such a frame is simply unresolved.
    try { fn = f.Symbol?.FunctionName; } catch { }
    if (string.IsNullOrEmpty(fn))
    {
        return module + "!?";
    }
    return module + "!" + fn;
}

/// <summary>The name of the sample's leaf frame (where the CPU was), or its image's "!?" when it has no stack.</summary>
/// <param name="s">The sample.</param>
/// <returns>The leaf's name.</returns>
static string LeafName(ICpuSample s)
{
    var frames = s.Stack?.Frames;
    if (frames != null && frames.Count > 0) return FrameName(frames[0]);
    return (s.Image?.FileName ?? "?") + "!?";
}

/// <summary>The command line, parsed; every default stated here.</summary>
sealed class Options
{
    /// <summary>The trace to read (a merged WPR .etl, compressed or not).</summary>
    public string Etl = "";
    /// <summary>The output files' common prefix: &lt;prefix&gt;.report.txt and &lt;prefix&gt;.&lt;tid&gt;.folded.txt.</summary>
    public string OutPrefix = "";
    /// <summary>The process whose samples count (its image name); also the only process whose images are symbolized.</summary>
    public string ProcessName = "Agentmaster.exe";
    /// <summary>How many of the busiest threads get a full section when no --tid is given.</summary>
    public int TopThreads = 4;
    /// <summary>Rows per table (the inclusive table gets 20 more).</summary>
    public int Rows = 45;
    /// <summary>The threads to report (--tid, repeatable); empty = the busiest TopThreads.</summary>
    public HashSet<int> Tids = new();
    /// <summary>Functions (substring of "module!function") to follow over time and below (--focus, repeatable).</summary>
    public List<string> Focus = new();
    /// <summary>How many frames below a focus function its callee chains show.</summary>
    public int FocusDepth = 4;
    /// <summary>The window's start, in seconds from the trace's start.</summary>
    public double From = 0;
    /// <summary>The window's end, in seconds from the trace's start (the end of the trace when not given).</summary>
    public double To = double.MaxValue;
    /// <summary>
    /// The symbol path: the build's own PDBs first, then Microsoft's server through a local cache on Q: (⚠ the first run
    /// downloads ~1 GB of OS PDBs; a symbol server is never consulted for a LIVE process here, only for this offline file).
    /// </summary>
    public string SymPath = @"Q:\buildserver\out\x20261204-2\symbols;srv*Q:\etl-sym*https://msdl.microsoft.com/download/symbols";
    /// <summary>Where TraceProcessing keeps its SymCache files (made from the PDBs once, reused by every later run).</summary>
    public string SymCache = @"Q:\etl-symcache";
    /// <summary>The modules whose frames count as OURS for the "innermost frame of ours" table (--ours, comma list).</summary>
    public string[] OurModules = { "TerminalApp.dll", "Agentmaster.exe", "Microsoft.Terminal.Control.dll", "TerminalConnection.dll", "Microsoft.Terminal.Settings.Model.dll", "Microsoft.Terminal.UI.dll", "Microsoft.Terminal.UI.Markdown.dll" };

    /// <summary>Whether a module is one of OurModules (case-insensitive file names).</summary>
    /// <param name="module">A module file name.</param>
    /// <returns>True for our code.</returns>
    public bool IsOurs(string module) => OurModules.Any(m => string.Equals(m, module, StringComparison.OrdinalIgnoreCase));

    /// <summary>Parses the arguments: the trace, the output prefix, then options.</summary>
    /// <param name="a">The command line.</param>
    /// <returns>The options.</returns>
    /// <exception cref="ArgumentException">Fewer than two arguments, an option without its value, or an unknown option.</exception>
    /// <exception cref="FormatException">A numeric option's value is not a number.</exception>
    public static Options Parse(string[] a)
    {
        if (a.Length < 2) throw new ArgumentException("usage: etlprof <trace.etl> <out-prefix> [options]");
        var o = new Options { Etl = a[0], OutPrefix = a[1] };
        for (int i = 2; i < a.Length; i++)
        {
            string v() => i + 1 < a.Length ? a[++i] : throw new ArgumentException("missing value for " + a[i]);
            switch (a[i])
            {
                case "--process": o.ProcessName = v(); break;
                case "--top-threads": o.TopThreads = int.Parse(v()); break;
                case "--rows": o.Rows = int.Parse(v()); break;
                case "--tid": o.Tids.Add(int.Parse(v())); break;
                case "--from": o.From = double.Parse(v()); break;
                case "--to": o.To = double.Parse(v()); break;
                case "--sym": o.SymPath = v(); break;
                case "--symcache": o.SymCache = v(); break;
                case "--ours": o.OurModules = v().Split(','); break;
                case "--focus": o.Focus.Add(v()); break;
                case "--focus-depth": o.FocusDepth = int.Parse(v()); break;
                default: throw new ArgumentException("unknown option " + a[i]);
            }
        }
        return o;
    }
}
