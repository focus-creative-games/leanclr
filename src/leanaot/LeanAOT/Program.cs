using System.Linq;
using System.Text;
using dnlib.DotNet;
using LeanAOT.GenerationPlan;
using LeanAOT.ToCpp;
using NLog;
using CommandLine;
using dnlib.DotNet;
using CommandLine.Text;

namespace LeanAOT;

internal class Program
{
    /// <summary>
    /// LeanAOT native CLI: -d searchDir -a AssemblyName -o outDir (assembly names without .dll).
    /// IL2CPP-compatible: --convert-to-cpp --assembly=path/to.dll ... --generatedcppdir=... [--symbols-folder=...] ...
    /// </summary>
    private sealed class CliOptions
    {
        [Option("calli-bridges-only", HelpText = "Generate native calli signature bridges for interpreted assemblies without AOT bodies.")]
        public bool CalliBridgesOnly { get; set; }

        [Option("calli-max-generic-instances", Default = 2048, HelpText = "Maximum distinct closed methods in native calli signature discovery.")]
        public int CalliMaxGenericInstances { get; set; }

        [Option("calli-max-generic-depth", Default = 32, HelpText = "Maximum expansion depth for generic native calli signatures.")]
        public int CalliMaxGenericDepth { get; set; }

        [Option('d', Required = false, HelpText = "DLL search directory. Can be specified multiple times. Not required if every --assembly is a full path to a .dll.")]
        public IEnumerable<string> DllSearchPaths { get; set; }

        [Option('a', "assembly", Required = false, HelpText = "Assembly to AOT: short name (with -d) or full path to .dll (IL2CPP style). Can be specified multiple times.")]
        public IEnumerable<string> Assemblies { get; set; }

        [Option('o', "output", Required = false, HelpText = "Output directory for generated C++ code (LeanAOT short form).")]
        public string OutputCodeDir { get; set; }

        [Option("generatedcppdir", Required = false, HelpText = "Output directory for generated C++ code (IL2CPP name, same as -o).")]
        public string GeneratedCppDir { get; set; }

        [Option("convert-to-cpp", Required = false, HelpText = "IL2CPP compatibility: request managed-to-C++ conversion (informational).")]
        public bool ConvertToCpp { get; set; }

        [Option("symbols-folder", Required = false, HelpText = "IL2CPP: symbols output folder (reserved).")]
        public string SymbolsFolder { get; set; }

        [Option("data-folder", Required = false, HelpText = "IL2CPP: data folder (reserved).")]
        public string DataFolder { get; set; }

        [Option("enable-analytics", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool EnableAnalytics { get; set; }

        [Option("emit-null-checks", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool EmitNullChecks { get; set; }

        [Option("enable-array-bounds-check", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool EnableArrayBoundsCheck { get; set; }

        [Option("emit-method-map", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool EmitMethodMap { get; set; }

        [Option("emit-source-mapping", Required = false, HelpText = "IL2CPP compatibility: emit managed-to-generated-C++ source mapping (reserved for codegen).")]
        public bool EmitSourceMapping { get; set; }

        /// <summary>
        /// tuanjie only.
        /// </summary>
        [Option("use-slim-meta-file-format", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool UseSlimMetaFileFormat { get; set; }

        [Option("generics-option", Required = false, HelpText = "IL2CPP generics option (reserved), e.g. None,EnableFullSharing.")]
        public string GenericsOption { get; set; }

        [Option("dotnetprofile", Required = false, HelpText = "IL2CPP: e.g. unityaot-linux (reserved).")]
        public string DotnetProfile { get; set; }

        [Option("incremental-g-c-time-slice", Required = false, HelpText = "IL2CPP: incremental GC time slice (reserved).")]
        public int? IncrementalGCTimeSlice { get; set; }

        [Option("profiler-report", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool ProfilerReport { get; set; }

        [Option("profiler-output-file", Required = false, HelpText = "IL2CPP: profiler trace output path (reserved).")]
        public string ProfilerOutputFile { get; set; }

        [Option("print-command-line", Required = false, HelpText = "Print the effective command line to stdout.")]
        public bool PrintCommandLine { get; set; }

        [Option("compiler-flags", Required = false, HelpText = "IL2CPP: C++ compiler flags (e.g. -fno-exceptions). Repeatable; stored in config, LeanAOT does not compile C++.")]
        public IEnumerable<string> CompilerFlags { get; set; }

        [Option("usymtool-path", Required = false, HelpText = "IL2CPP: usym tool path (reserved).")]
        public string UsymToolPath { get; set; }

        [Option("static-lib-il2-cpp", Required = false, HelpText = "IL2CPP: static lib il2cpp path (reserved).")]
        public bool StaticLibIl2CppPath { get; set; }

        [Option("map-file-parser", Required = false, HelpText = "IL2CPP: map file parser executable path (reserved).")]
        public string MapFileParser { get; set; }

        [Option("directory", Required = false, HelpText = "IL2CPP: managed assemblies directory. Used to auto-discover assemblies when --assembly is omitted.")]
        public string Directory { get; set; }

        [Option("baselib-directory", Required = false, HelpText = "IL2CPP: baselib directory path (reserved).")]
        public string BaseLibDirectory { get; set; }

        [Option("avoid-dynamic-library-copy", Required = false, HelpText = "IL2CPP compatibility flag (reserved).")]
        public bool AvoidDynamicLibraryCopy { get; set; }

        [Option("stats-output-dir", Required = false, HelpText = "IL2CPP: stats output directory (reserved).")]
        public string StatsOutputDir { get; set; }

        /// <summary>
        /// LeanAOT-only: <c>aot.xml</c> rule paths (repeat option for multiple files). See docs/aot-rule-file-design.md.
        /// </summary>
        [Option("leanaot-aot-rule-file", Required = false, HelpText = "LeanAOT-only: path to an aot.xml rule file (repeat for multiple files).")]
        public IEnumerable<string> AotMethodRuleFiles { get; set; }

        [Option("leanaot-max-generic-instances", Default = 2048, HelpText = "Maximum closed generic AOT instances (0 disables discovery).")]
        public int MaxGenericInstances { get; set; }

        [Option("leanaot-max-generic-depth", Default = 32, HelpText = "Maximum closed generic call expansion depth.")]
        public int MaxGenericDepth { get; set; }

        [Option("leanaot-lightweight-returns", HelpText = "Opt-in scalar ABI for AOT void and aligned managed reference returns; runtime APIs keep Result.")]
        public bool LightweightAotReturns { get; set; }

        [Option("leanaot-packed-int32-returns", HelpText = "Opt-in 64-bit scalar result ABI for AOT int/uint returns; independent of lightweight void/reference returns.")]
        public bool PackedInt32AotReturns { get; set; }

        [Option("leanaot-status-out-returns", HelpText = "Opt-in status plus explicit output pointer for AOT long/ulong/double/struct returns.")]
        public bool StatusOutAotReturns { get; set; }

        [Option("leanaot-share-reference-generics", HelpText = "Share metadata-independent generic reference bodies; keep actual runtime contexts and specialized fallback.")]
        public bool ShareReferenceGenerics { get; set; }

        [Option("leanaot-disable-box-null-folding", HelpText = "Keep boxing before null tests.")]
        public bool DisableBoxNullFolding { get; set; }

        [Option("leanaot-disable-typeof-fusion", HelpText = "Keep calls to Type.GetTypeFromHandle.")]
        public bool DisableTypeOfFusion { get; set; }

        [Option("leanaot-diagnostics", Default = "off", HelpText = "Generated method probes: off, stack (BASIC with LEANCLR_BASIC_STACK or FULL), full (FULL). Independent of PGO.")]
        public string Diagnostics { get; set; }

        [Option("leanaot-diagnostics-filter", HelpText = "Only instrument bodies whose assembly!signature contains this ordinal substring.")]
        public string DiagnosticsFilter { get; set; }

        [Option("leanaot-diagnostics-compact", HelpText = "Prefer a single method body over specializing short diagnostic paths.")]
        public bool CompactDiagnostics { get; set; }

        [Option("leanaot-interface-call-cache", HelpText = "Opt-in bounded stack-local target caches for interface callsites in loops.")]
        public bool InterfaceCallCache { get; set; }

        [Option("leanaot-interface-cache-entries", Default = 1, HelpText = "Receiver capacity per cached interface callsite: 1 (up to four sites) or 2 (up to two sites); requires --leanaot-interface-call-cache to enable.")]
        public int InterfaceCallCacheEntries { get; set; }
        [Option("leanaot-profiled-interface-caches", HelpText = "Use fingerprint-validated PGO receiver hints for bounded per-site interface cache capacities.")]
        public bool ProfiledInterfaceCaches { get; set; }

        /// <summary>
        /// LeanAOT-only: PGO-generated exact include lists (repeat for multiple files).
        /// </summary>
        [Option("leanaot-pgo-rule-file", Required = false, HelpText = "LeanAOT-only: path to a PGO rule file with exact method signatures (repeat for multiple files).")]
        public IEnumerable<string> PgoRuleFiles { get; set; }

        /// <summary>
        /// LeanAOT-only: assembly short names (same as <c>-a</c> / <c>--assembly</c>, without .dll) to omit from <c>global-metadata.dat</c> only.
        /// </summary>
        [Option("leanaot-exclude-assembly-from-global-metadata", Required = false, HelpText = "LeanAOT-only: assembly short name to omit from global-metadata.dat only (repeat for multiple); must appear in -a/--assembly list.")]
        public IEnumerable<string> AssembliesExcludedFromGlobalMetadata { get; set; }

        [Option("leanaot-enable-layout-validation", Required = false, HelpText = "LeanAOT-only: enable managed type layout validation in codegen (default off).")]
        public bool LeanAotEnableLayoutValidation { get; set; }

        [Option("leanaot-enable-pgo-profile", Required = false, HelpText = "LeanAOT-only: emit PGO profile instrumentation in generated code.")]
        public bool LeanAotEnablePgoProfile { get; set; }

        [Option("leanaot-may-throw-exception-in-icall", Required = false, HelpText = "LeanAOT-only: enable may throw exception in icall (default off).")]
        public bool LeanAotMayThrowExceptionInIcall { get; set; }

        [Option("leanaot-runtime-api-profile", Required = false, HelpText = "LeanAOT-only: runtime API profile to load. Defaults to LEANCLR_RUNTIME_API_PROFILE or coreclr-net10.")]
        public string LeanAotRuntimeApiProfile { get; set; }

        [Option("leanaot-unity-version", Required = false, HelpText = "LeanAOT-only: Unity editor version string (e.g. 6000.0.4f1).")]
        public string LeanAotUnityVersion { get; set; }

        /// <summary>
        /// LeanAOT-only: flat copy of managed assemblies (by assembly file name) for stripped duplicate staging.
        /// </summary>
        [Option("leanaot-managed-stripped-duplicate-path", Required = false, HelpText = "LeanAOT-only: copy -a/--assembly DLLs into this directory using only the assembly file name (ignore source path).")]
        public string LeanAotManagedStrippedDuplicatePath { get; set; }
    }

    private static Logger s_logger;

    private static void SetupApp()
    {
        ConsoleUtil.EnableQuickEditMode(false);
        Console.OutputEncoding = Encoding.UTF8;
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

        int processorCount = Environment.ProcessorCount;
        ThreadPool.SetMinThreads(Math.Max(4, processorCount), 0);
        ThreadPool.SetMaxThreads(Math.Max(16, processorCount * 2), 2);

        var nlogConfigPath = Path.Combine(AppContext.BaseDirectory, "nlog.xml");
        LogManager.Setup().LoadConfigurationFromFile(nlogConfigPath);
        s_logger = LogManager.GetCurrentClassLogger();
    }

    static void Main(string[] args)
    {
        SetupApp();

        int exitCode = 0;
        var helpWriter = new StringWriter();
        var parser = new Parser(settings =>
        {
            settings.AllowMultiInstance = true;
            settings.CaseInsensitiveEnumValues = true;
            settings.HelpWriter = helpWriter;
            settings.IgnoreUnknownArguments = true;
        });
        string[] effectiveArgs;
        try
        {
            var primary = GetEffectiveCommandLineArgs(args ?? Array.Empty<string>());
            effectiveArgs = MergeLeanAotExtraArgsFromEnvironment(primary);
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex.Message);
            Environment.Exit(1);
            return;
        }

        var normalizedArgs = NormalizeSingleDashLongOptions(effectiveArgs);
        var parseResult = parser.ParseArguments<CliOptions>(normalizedArgs);
        if (parseResult.Tag == ParserResultType.NotParsed)
        {
            Console.Error.WriteLine(helpWriter.ToString());
            Environment.Exit(1);
        }
        parseResult
            .WithParsed(options =>
            {
                if (options.PrintCommandLine)
                {
                    Console.WriteLine(string.Join(" ", effectiveArgs.Select(a => a.Contains(' ') ? $"\"{a}\"" : a)));
                }

                if (!TryNormalizeCli(options, out var dllSearchPaths, out var aotAssemblyNames, out var outputCodeDir, out var errorMessage))
                {
                    s_logger.Error(errorMessage);
                    exitCode = 1;
                    return;
                }

                try
                {
                    var runtimeApiCatalog = LoadRuntimeApiCatalogFromCurrentDirectory(options.LeanAotRuntimeApiProfile);
                    Run(dllSearchPaths, aotAssemblyNames, outputCodeDir, options, runtimeApiCatalog);
                }
                catch (Exception ex) when (ex is IOException || ex is InvalidDataException || ex is ArgumentException)
                {
                    s_logger.Error(ex, "Failed to load runtime API catalog.");
                    exitCode = 1;
                }
                catch (AotRuleFileException ex)
                {
                    s_logger.Error(ex, ex.Message);
                    exitCode = 1;
                }
                catch (AotRuleConflictException ex)
                {
                    s_logger.Error(ex, ex.Message);
                    exitCode = 1;
                }
            });
        Environment.ExitCode = exitCode;
    }

    private static RuntimeApiCatalog LoadRuntimeApiCatalogFromCurrentDirectory(string requestedProfile)
    {
        var baseDir = AppContext.BaseDirectory;
        var profile = string.IsNullOrWhiteSpace(requestedProfile)
            ? Environment.GetEnvironmentVariable("LEANCLR_RUNTIME_API_PROFILE")
            : requestedProfile;
        var catalog = RuntimeApiCatalog.LoadFromDirectory(baseDir, string.IsNullOrWhiteSpace(profile) ? "mono-4.5" : profile.Trim());
        s_logger.Info(
            "Loaded runtime API profile {0} from {1}: core_modules={2}, icalls={3}, intrinsics={4}, icalls_newobj={5}, intrinsics_newobj={6}, static_linked_pinvoke_dlls={7}, static_linked_pinvoke_methods={8}",
            catalog.ProfileName,
            catalog.SourceDirectory,
            catalog.CoreLibraryModuleCount,
            catalog.IcallCount,
            catalog.IntrinsicCount,
            catalog.IcallNewobjCount,
            catalog.IntrinsicNewobjCount,
            catalog.StaticLinkedPInvokeDllCount,
            catalog.StaticLinkedPInvokeMethodCount);
        return catalog;
    }

    private static bool TryNormalizeCli(
        CliOptions options,
        out List<string> dllSearchPaths,
        out List<string> aotAssemblyNames,
        out string outputCodeDir,
        out string errorMessage)
    {
        dllSearchPaths = new List<string>();
        aotAssemblyNames = new List<string>();
        outputCodeDir = null;
        errorMessage = null;

        if (options.InterfaceCallCacheEntries != 1 && options.InterfaceCallCacheEntries != 2)
        {
            errorMessage = "--leanaot-interface-cache-entries must be 1 or 2.";
            return false;
        }

        var rawAssemblies = options.Assemblies?.ToList() ?? new List<string>();
        if (rawAssemblies.Count == 0 && !string.IsNullOrWhiteSpace(options.Directory))
        {
            var managedDir = Path.GetFullPath(options.Directory.Trim());
            if (!System.IO.Directory.Exists(managedDir))
            {
                errorMessage = $"Managed directory not found: {managedDir}";
                return false;
            }

            AddUniquePath(dllSearchPaths, managedDir);
            rawAssemblies.AddRange(System.IO.Directory.EnumerateFiles(managedDir, "*.dll", SearchOption.TopDirectoryOnly)
                .Select(Path.GetFileName));
        }

        if (rawAssemblies.Count == 0)
        {
            errorMessage = "Missing required input: specify at least one assembly (-a / --assembly), or use --directory to auto-discover DLLs.";
            return false;
        }

        foreach (var d in options.DllSearchPaths ?? Enumerable.Empty<string>())
        {
            if (string.IsNullOrWhiteSpace(d))
                continue;
            AddUniquePath(dllSearchPaths, Path.GetFullPath(d));
        }

        foreach (var raw in rawAssemblies)
        {
            if (string.IsNullOrWhiteSpace(raw))
                continue;
            var trimmed = raw.Trim();
            var name = GetAssemblyShortName(trimmed);
            if (!aotAssemblyNames.Contains(name, StringComparer.OrdinalIgnoreCase))
                aotAssemblyNames.Add(name);
            var dir = Path.GetDirectoryName(trimmed);
            if (!string.IsNullOrEmpty(dir) && !dllSearchPaths.Contains(dir, StringComparer.OrdinalIgnoreCase))
                dllSearchPaths.Add(dir);
        }

        if (dllSearchPaths.Count == 0)
        {
            errorMessage =
                "No DLL search path: use -d for each search directory, or pass full paths with --assembly=path/to.dll (IL2CPP style).";
            return false;
        }

        outputCodeDir = !string.IsNullOrWhiteSpace(options.GeneratedCppDir)
            ? options.GeneratedCppDir.Trim()
            : options.OutputCodeDir?.Trim();
        if (string.IsNullOrEmpty(outputCodeDir))
        {
            errorMessage = "Missing output directory: use -o / --output or --generatedcppdir (IL2CPP).";
            return false;
        }

        foreach (var rawRule in options.AotMethodRuleFiles ?? Enumerable.Empty<string>())
        {
            if (string.IsNullOrWhiteSpace(rawRule))
                continue;
            var rulePath = Path.GetFullPath(rawRule.Trim());
            if (!File.Exists(rulePath))
            {
                errorMessage = $"AOT rule file not found: {rulePath}";
                return false;
            }
        }

        foreach (var rawRule in options.PgoRuleFiles ?? Enumerable.Empty<string>())
        {
            if (string.IsNullOrWhiteSpace(rawRule))
                continue;
            var rulePath = Path.GetFullPath(rawRule.Trim());
            if (!File.Exists(rulePath))
            {
                errorMessage = $"PGO rule file not found: {rulePath}";
                return false;
            }
        }

        foreach (var excludedAssName in options.AssembliesExcludedFromGlobalMetadata ?? Enumerable.Empty<string>())
        {
            if (string.IsNullOrWhiteSpace(excludedAssName))
                continue;
            if (!aotAssemblyNames.Contains(excludedAssName, StringComparer.OrdinalIgnoreCase))
            {
                errorMessage =
                    $"Assembly '{excludedAssName}' is not in the AOT assembly list; --leanaot-exclude-assembly-from-global-metadata only applies to assemblies passed via -a/--assembly (or discovered with --directory).";
                return false;
            }
        }

        return true;
    }

    private static string GetAssemblyShortName(string assemblyInput)
    {
        var fileName = Path.GetFileName(assemblyInput);
        if (fileName.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
        {
            return Path.GetFileNameWithoutExtension(fileName);
        }

        return fileName;
    }

    /// <summary>
    /// Appends tokens from <c>LEANAOT_EXTRA_ARGS</c> after Unity argv / rsp.
    /// Same token rules as Unity rsp: whitespace split, double quotes for spaces.
    /// </summary>
    private static string[] MergeLeanAotExtraArgsFromEnvironment(string[] primaryArgs)
    {
        var extraRaw = Environment.GetEnvironmentVariable("LEANAOT_EXTRA_ARGS");
        if (string.IsNullOrWhiteSpace(extraRaw))
            return primaryArgs ?? Array.Empty<string>();

        var line = extraRaw.Replace("\r\n", " ").Replace("\r", " ").Replace("\n", " ").Trim();
        if (line.Length == 0)
            return primaryArgs ?? Array.Empty<string>();

        var extraTokens = TokenizeUnityRspSingleLine(line).Select(NormalizeUnityRspArgument).Where(t => t.Length > 0).ToArray();
        if (extraTokens.Length == 0)
            return primaryArgs ?? Array.Empty<string>();

        if (primaryArgs == null || primaryArgs.Length == 0)
            return extraTokens;

        var merged = new string[primaryArgs.Length + extraTokens.Length];
        primaryArgs.CopyTo(merged, 0);
        extraTokens.CopyTo(merged, primaryArgs.Length);
        return merged;
    }

    private static string[] GetEffectiveCommandLineArgs(string[] args)
    {
        var list = new List<string>();
        foreach (var a in args)
        {
            if (string.IsNullOrWhiteSpace(a))
                continue;
            list.Add(UnwrapOuterQuotes(a.Trim()));
        }

        if (list.Count == 1 && list[0].Length > 0 && list[0][0] == '@')
        {
            var rspPath = UnwrapOuterQuotes(list[0].Substring(1).Trim());
            if (string.IsNullOrEmpty(rspPath))
                return list.ToArray();

            var fullPath = Path.GetFullPath(rspPath);
            if (!File.Exists(fullPath))
                throw new FileNotFoundException($"Response file not found: {fullPath}");

            return ReadUnityRspFile(fullPath);
        }

        return list.ToArray();
    }

    private static string UnwrapOuterQuotes(string token)
    {
        if (string.IsNullOrEmpty(token))
            return token;
        var t = token.Trim();
        if (t.Length >= 2 && t[0] == '"' && t[^1] == '"')
            return t[1..^1].Trim();
        return t;
    }

    private static string[] ReadUnityRspFile(string fullPath)
    {
        var raw = File.ReadAllText(fullPath).Trim();
        if (raw.Length == 0)
            return Array.Empty<string>();

        // 逻辑单行：换行视为空格（Unity 语义上只有一行）
        var line = raw.Replace("\r\n", " ").Replace("\r", " ").Replace("\n", " ").Trim();
        if (line.Length == 0)
            return Array.Empty<string>();
        if (line[0] == '#')
            return Array.Empty<string>();

        return TokenizeUnityRspSingleLine(line).Select(NormalizeUnityRspArgument).ToArray();
    }

    private static List<string> TokenizeUnityRspSingleLine(string line)
    {
        var tokens = new List<string>();
        var i = 0;
        while (i < line.Length)
        {
            while (i < line.Length && char.IsWhiteSpace(line[i]))
                i++;
            if (i >= line.Length)
                break;

            if (line[i] == '"')
            {
                i++;
                var sb = new StringBuilder();
                while (i < line.Length)
                {
                    if (line[i] == '"')
                    {
                        if (i + 1 < line.Length && line[i + 1] == '"')
                        {
                            sb.Append('"');
                            i += 2;
                            continue;
                        }

                        i++;
                        break;
                    }

                    sb.Append(line[i]);
                    i++;
                }

                tokens.Add(sb.ToString());
            }
            else
            {
                var start = i;
                while (i < line.Length && !char.IsWhiteSpace(line[i]))
                    i++;
                tokens.Add(line.Substring(start, i - start));
            }
        }

        return tokens;
    }

    private static string NormalizeUnityRspArgument(string token)
    {
        var eq = token.IndexOf('=');
        if (eq < 0)
            return token;

        var prefix = token.Substring(0, eq + 1);
        var valueStr = token.Substring(eq + 1).Trim();
        valueStr = StripUnityQuotedValue(valueStr);
        return prefix + valueStr;
    }

    private static string StripUnityQuotedValue(string value)
    {
        var v = value.Trim();
        if (v.Length >= 2 && v[0] == '"' && v[^1] == '"')
            return v[1..^1];
        return v;
    }

    private static string[] NormalizeSingleDashLongOptions(IEnumerable<string> args)
    {
        return args.Select(a =>
        {
            if (string.IsNullOrEmpty(a) || !a.StartsWith("-") || a.StartsWith("--"))
                return a;
            if (a.Length <= 2)
                return a;

            var eqIndex = a.IndexOf('=');
            var optionName = eqIndex >= 0 ? a.Substring(1, eqIndex - 1) : a.Substring(1);
            if (optionName.Length > 1 && optionName.Contains('-'))
                return "--" + a.Substring(1);
            return a;
        }).ToArray();
    }

    private static void AddUniquePath(List<string> list, string path)
    {
        if (string.IsNullOrEmpty(path))
            return;
        if (!list.Contains(path, StringComparer.OrdinalIgnoreCase))
            list.Add(path);
    }

    private static void ApplyIl2CppOptionsToGlobalConfig(GlobalConfig config, CliOptions options)
    {
        config.CalliBridgesOnly = options.CalliBridgesOnly;
        if (options.CalliMaxGenericInstances < 0 || options.CalliMaxGenericDepth < 0)
            throw new ArgumentException("Native calli generic limits must be non-negative.");
        config.CalliMaxGenericInstances = options.CalliMaxGenericInstances;
        config.CalliMaxGenericDepth = options.CalliMaxGenericDepth;
        config.ConvertToCpp = options.ConvertToCpp;
        config.EnableAnalytics = options.EnableAnalytics;
        config.EmitNullChecks = options.EmitNullChecks;
        config.LightweightAotReturns = options.LightweightAotReturns;
        config.PackedInt32AotReturns = options.PackedInt32AotReturns;
        config.StatusOutAotReturns = options.StatusOutAotReturns;
        config.ShareReferenceGenerics = options.ShareReferenceGenerics;
        config.DisableBoxNullFolding = options.DisableBoxNullFolding;
        config.DisableTypeOfFusion = options.DisableTypeOfFusion;
        config.DiagnosticsLevel = (options.Diagnostics ?? "off").ToLowerInvariant() switch
        {
            "off" => 0,
            "stack" => 1,
            "full" => 2,
            _ => throw new ArgumentException("--leanaot-diagnostics must be off, stack or full")
        };
        config.DiagnosticsFilter = options.DiagnosticsFilter;
        config.CompactDiagnostics = options.CompactDiagnostics;
        if (config.DiagnosticsLevel == 0 && !string.IsNullOrEmpty(config.DiagnosticsFilter))
            throw new ArgumentException("--leanaot-diagnostics-filter requires stack or full probes");
        config.InterfaceCallCache = options.InterfaceCallCache;
        config.InterfaceCallCacheEntries = options.InterfaceCallCacheEntries;
        config.ProfiledInterfaceCaches = options.ProfiledInterfaceCaches;
        config.EnableArrayBoundsCheck = options.EnableArrayBoundsCheck;
        config.EmitMethodMap = options.EmitMethodMap;
        config.EmitSourceMapping = options.EmitSourceMapping;
        config.UseSlimMetaFileFormat = options.UseSlimMetaFileFormat;
        config.GenericsOption = options.GenericsOption;
        config.DotnetProfile = options.DotnetProfile;
        config.IncrementalGCTimeSlice = options.IncrementalGCTimeSlice;
        config.ProfilerReport = options.ProfilerReport;
        config.ProfilerOutputFile = options.ProfilerOutputFile;
        config.PrintCommandLine = options.PrintCommandLine;
        config.SymbolsFolder = options.SymbolsFolder ?? (!string.IsNullOrWhiteSpace(options.GeneratedCppDir) ? Path.Combine(options.GeneratedCppDir, "Symbols") : null);
        // in unity 2019 and 2021, the data folder is under generated cpp dir.
        config.DataFolder = options.DataFolder ?? (!string.IsNullOrWhiteSpace(options.GeneratedCppDir) ? Path.Combine(options.GeneratedCppDir, "Data") : null);
        config.MapFileParser = options.MapFileParser;
        config.BaseLibDirectory = options.BaseLibDirectory;
        config.AvoidDynamicLibraryCopy = options.AvoidDynamicLibraryCopy;
        config.StatsOutputDir = options.StatsOutputDir;
        config.CompilerFlags = NormalizeCompilerFlags(options.CompilerFlags);
        config.EnableLayoutValidation = options.LeanAotEnableLayoutValidation;
        config.EnableProfileInstrumentation = options.LeanAotEnablePgoProfile;
        if (options.LeanAotEnableLayoutValidation)
        {
            s_logger.Info("LeanAOT layout validation enabled (--leanaot-enable-layout-validation).");
        }
        if (options.LeanAotEnablePgoProfile)
        {
            s_logger.Info("LeanAOT profile instrumentation enabled (--leanaot-enable-pgo-profile).");
        }
        config.MayThrowExceptionInIcall = options.LeanAotMayThrowExceptionInIcall;
        config.UnityVersion = string.IsNullOrWhiteSpace(options.LeanAotUnityVersion)
            ? null
            : options.LeanAotUnityVersion.Trim();

        config.AotMethodRuleFiles = (options.AotMethodRuleFiles ?? Enumerable.Empty<string>())
            .Where(s => !string.IsNullOrWhiteSpace(s))
            .Select(s => Path.GetFullPath(s.Trim()))
            .ToList();

        if (config.AotMethodRuleFiles is { Count: > 0 })
        {
            foreach (var rulePath in config.AotMethodRuleFiles)
                s_logger.Info("LeanAOT AOT rule file: {0}", rulePath);
        }

        config.PgoRuleFiles = (options.PgoRuleFiles ?? Enumerable.Empty<string>())
            .Where(s => !string.IsNullOrWhiteSpace(s))
            .Select(s => Path.GetFullPath(s.Trim()))
            .ToList();

        if (config.PgoRuleFiles is { Count: > 0 })
        {
            foreach (var rulePath in config.PgoRuleFiles)
                s_logger.Info("LeanAOT PGO rule file: {0}", rulePath);
        }

        config.AssembliesExcludedFromGlobalMetadata = new List<string>();
        foreach (var raw in options.AssembliesExcludedFromGlobalMetadata ?? Enumerable.Empty<string>())
        {
            if (string.IsNullOrWhiteSpace(raw))
                continue;
            var shortName = Path.GetFileName(raw.Trim());
            if (config.AssembliesExcludedFromGlobalMetadata.Contains(shortName, StringComparer.OrdinalIgnoreCase))
                continue;
            config.AssembliesExcludedFromGlobalMetadata.Add(shortName);
        }

        if (config.AssembliesExcludedFromGlobalMetadata.Count > 0)
            s_logger.Info("LeanAOT assemblies excluded from global-metadata.dat: {0}", string.Join(", ", config.AssembliesExcludedFromGlobalMetadata));

        config.ManagedStrippedDuplicatePath = string.IsNullOrWhiteSpace(options.LeanAotManagedStrippedDuplicatePath)
            ? null
            : options.LeanAotManagedStrippedDuplicatePath.Trim();
    }

    private static string NormalizeCompilerFlags(IEnumerable<string> rawParts)
    {
        if (rawParts == null)
            return null;
        var tokens = new List<string>();
        foreach (var raw in rawParts)
        {
            if (string.IsNullOrWhiteSpace(raw))
                continue;
            var t = raw.Trim().Replace("\r", string.Empty).Trim();
            if (t.Length > 0)
                tokens.Add(t);
        }
        return tokens.Count == 0 ? null : string.Join(" ", tokens);
    }

    private static void EnsureEmptyProfilerOutputFile(GlobalConfig config)
    {
        var path = config.ProfilerOutputFile?.Trim();
        if (string.IsNullOrEmpty(path))
            return;

        var full = Path.GetFullPath(path);
        var dir = Path.GetDirectoryName(full);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);
        File.WriteAllText(full, string.Empty);
        s_logger.Info("Created empty profiler output file: {0}", full);
    }

    private static void Run(List<string> dllSearchPaths, List<string> aotAssemblyNames, string outputCodeDir, CliOptions il2CppOptions,
                            RuntimeApiCatalog runtimeApiCatalog)
    {
        var generator = new CppGenerator();
        var assemblyCache = new Core.AssemblyCache(new Core.MultiDirectoryAssemblyResolver(dllSearchPaths));

        var rulePaths = (il2CppOptions.AotMethodRuleFiles ?? Enumerable.Empty<string>())
            .Where(s => !string.IsNullOrWhiteSpace(s))
            .Select(s => Path.GetFullPath(s.Trim()))
            .ToList();
        AotMethodRulesEvaluator aotRules = null;
        if (rulePaths.Count > 0)
            aotRules = new AotMethodRulesEvaluator(rulePaths, assemblyCache, aotAssemblyNames);

        var pgoRulePaths = (il2CppOptions.PgoRuleFiles ?? Enumerable.Empty<string>())
            .Where(s => !string.IsNullOrWhiteSpace(s))
            .Select(s => Path.GetFullPath(s.Trim()))
            .ToList();
        PgoMethodIncludeIndex pgoIncludeIndex = PgoMethodIncludeIndex.Load(pgoRulePaths);
        if (pgoIncludeIndex != null)
        {
            foreach (var ass in pgoIncludeIndex.RestrictedAssemblies)
                s_logger.Info("LeanAOT PGO include assembly {0}: {1} method(s)", ass, pgoIncludeIndex.GetIncludeCount(ass));
        }

        var manifestArgs = new ManifestArgs()
        {
            assemblyCache = assemblyCache,
            aotAssemblyNames = aotAssemblyNames,
            AotRulesEvaluator = aotRules,
            PgoIncludeIndex = pgoIncludeIndex,
            MaxGenericInstances = il2CppOptions.MaxGenericInstances,
            MaxGenericDepth = il2CppOptions.MaxGenericDepth,
            ShouldSkipUnsupportedRuntimeMethod = method => UsesRuntimeImport(method, runtimeApiCatalog) || ShouldSkipUnsupportedRuntimeIntrinsic(method, runtimeApiCatalog),
            RuntimeMethodFallbackReason = method => runtimeApiCatalog.IsRuntimeImplemented(method) ? "runtime-native-binding" : null,
        };
        var manifest = new Manifest(manifestArgs);


        var metaService = new MetadataService();
        var globalServices = new GlobalServices()
        {
            Config = new GlobalConfig(),
            ManifestService = new ManifestService(manifest),
            TypeNameService = new TypeNameService(metaService),
            InvokerService = new InvokerService(metaService),
            DirectCallBridgeService = new DirectCallBridgeService(metaService),
            MonoPInvokeCallbackService = new MonoPInvokeCallbackService(metaService),
            MetadataService = metaService,
            RuntimeApiCatalog = runtimeApiCatalog,
        };
        ApplyIl2CppOptionsToGlobalConfig(globalServices.Config, il2CppOptions);
        globalServices.Config.PgoIncludeIndex = pgoIncludeIndex;
        if (il2CppOptions.ProfiledInterfaceCaches && (!il2CppOptions.InterfaceCallCache || pgoRulePaths.Count == 0))
            throw new ArgumentException("--leanaot-profiled-interface-caches requires --leanaot-interface-call-cache and a PGO rule file.");
        GlobalServices.Inst = globalServices;

        EnsureEmptyProfilerOutputFile(globalServices.Config);

        var confBuilder = new GenerationConfigBuilder()
        {
            outputCodeDir = outputCodeDir,
            manifest = manifest,
            dllSearchPaths = dllSearchPaths,
            assemblyCache = assemblyCache,
        };
        if (Directory.Exists(confBuilder.outputCodeDir))
        {
            Directory.Delete(confBuilder.outputCodeDir, true);
        }
        Directory.CreateDirectory(confBuilder.outputCodeDir);
        var conf = confBuilder.Build();
        generator.Generate(conf);
        System.IO.Directory.CreateDirectory(outputCodeDir);
        System.IO.File.WriteAllText(System.IO.Path.Combine(outputCodeDir, "generic-aot-report.json"),
            System.Text.Json.JsonSerializer.Serialize(new
            {
                schema = 1,
                instruction_optimizations = globalServices.Config.InstructionOptimizations,
                diagnostics = new
                {
                    level = globalServices.Config.DiagnosticsLevel,
                    filter = globalServices.Config.DiagnosticsFilter,
                    bodies = globalServices.Config.DiagnosticBodies,
                    split_bodies = globalServices.Config.DiagnosticSplitBodies,
                    sites = globalServices.Config.DiagnosticSites,
                    omitted = globalServices.Config.DiagnosticOmitted,
                    coverage = globalServices.Config.DiagnosticBodies + globalServices.Config.DiagnosticOmitted == 0
                        ? (double?)null
                        : (double)globalServices.Config.DiagnosticBodies / (globalServices.Config.DiagnosticBodies + globalServices.Config.DiagnosticOmitted),
                },
                max_instances = manifestArgs.MaxGenericInstances,
                max_depth = manifestArgs.MaxGenericDepth,
                return_protocol = globalServices.Config.LightweightAotReturns ? "lightweight-void-reference" : "result",
                packed_int32_returns = globalServices.Config.PackedInt32AotReturns,
                status_out_returns = globalServices.Config.StatusOutAotReturns,
                return_protocol_flags = (globalServices.Config.LightweightAotReturns ? 1 : 0) | (globalServices.Config.PackedInt32AotReturns ? 2 : 0) | (globalServices.Config.StatusOutAotReturns ? 4 : 0),
                interface_call_cache = globalServices.Config.InterfaceCallCache,
                interface_call_cache_entries = globalServices.Config.InterfaceCallCache ? globalServices.Config.InterfaceCallCacheEntries : 0,
                profiled_interface_caches = globalServices.Config.ProfiledInterfaceCaches,
                interface_cache_decisions = globalServices.Config.InterfaceCacheDecisions,
                generic_registry = "global-sorted-fnv1a64",
                reference_generic_sharing = globalServices.Config.ShareReferenceGenerics,
                shared_reference_bindings = globalServices.ReferenceSharing.Bindings.Select(p => new { instance = p.Instance, body = p.Body }),
                generic_body_count = manifest.GenericMethodPlans.Select(p => Manifest.GenericInstanceKey(globalServices.ReferenceSharing.Canonicalize(p.Method))).Distinct().Count(),
                instances = manifest.GenericMethodPlans.Select(p => new { method = p.Method.FullName, key = p.Key, depth = p.Depth }),
                fallbacks = manifest.GenericFallbacks,
                method_fallbacks = manifest.MethodFallbacks,
                normal_path_methods = manifest.AssemblyPlans.Values.SelectMany(p => p.MethodPlans)
                    .Where(p => p.MethodDef.HasBody && p.MethodDef.Body.HasExceptionHandlers).Select(p => p.MethodDef.FullName),
                generic_normal_path_methods = manifest.GenericMethodPlans.Where(p => p.Method.ResolveMethodDef().Body.HasExceptionHandlers)
                    .Select(p => new { method = p.Method.FullName, key = p.Key }),
            }, new System.Text.Json.JsonSerializerOptions { WriteIndented = true }));

        Il2CppCompatibilityOutputs.EmitIfRequested(globalServices.Config, manifest, dllSearchPaths, aotAssemblyNames, metaService);
    }

    // These imports are provided as VM invokers, not native function pointers.
    private static bool UsesRuntimeImport(MethodDef method, RuntimeApiCatalog catalog)
    {
        if (!method.IsPinvokeImpl || method.ImplMap == null || catalog.ProfileName != "coreclr-net10")
            return false;
        string dll = method.ImplMap.Module.Name.String;
        string entry = method.ImplMap.Name.String;
        if (catalog.IsStaticLinked(dll, entry))
            return false;
        if (dll.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
            dll = dll.Substring(0, dll.Length - 4);
        if (dll.Equals("kernel32", StringComparison.OrdinalIgnoreCase) || dll.StartsWith("api-ms-win-core-", StringComparison.OrdinalIgnoreCase))
            return entry is "QueryPerformanceCounter" or "QueryPerformanceFrequency" or "SetThreadErrorMode" or "GetTimeZoneInformation" or "GetDynamicTimeZoneInformation";
        if (dll.Equals("bcrypt", StringComparison.OrdinalIgnoreCase))
            return entry is "BCryptGenRandom" or "BCryptHash" or "BCryptCreateHash" or "BCryptHashData" or "BCryptFinishHash" or "BCryptDestroyHash"
                or "BCryptOpenAlgorithmProvider" or "BCryptCloseAlgorithmProvider" or "BCryptSetProperty" or "BCryptGetProperty"
                or "BCryptGenerateSymmetricKey" or "BCryptImportKey" or "BCryptDestroyKey" or "BCryptEncrypt" or "BCryptDecrypt";
        if (dll.Equals("advapi32", StringComparison.OrdinalIgnoreCase) || dll.StartsWith("api-ms-win-security-", StringComparison.OrdinalIgnoreCase))
            return entry is "RegOpenKeyEx" or "RegOpenKeyExW" or "RegQueryValueEx" or "RegQueryValueExW" or "RegEnumKeyEx" or "RegEnumKeyExW" or "RegEnumValue" or "RegEnumValueW" or "RegCloseKey";
        return dll.Equals("QCall", StringComparison.OrdinalIgnoreCase) &&
            entry is "Delegate_InternalEqualMethodHandles" or "AssemblyNative_GetManifestResourceNames" or "MethodBase_GetCurrentMethod";
    }

    private static bool ShouldSkipUnsupportedRuntimeIntrinsic(MethodDef method, RuntimeApiCatalog runtimeApiCatalog)
    {
        if (method == null || runtimeApiCatalog == null || !runtimeApiCatalog.IsCoreLibraryModule(method.Module))
        {
            return false;
        }

        bool isRuntimeIntrinsicsType = method.DeclaringType.FullName.StartsWith("System.Runtime.Intrinsics.", StringComparison.Ordinal) ||
            method.DeclaringType.FullName == "System.Runtime.Intrinsics";
        bool isMarkedIntrinsic = method.CustomAttributes.Any(IsIntrinsicAttribute) ||
            method.DeclaringType.CustomAttributes.Any(IsIntrinsicAttribute);
        if (!isRuntimeIntrinsicsType && !isMarkedIntrinsic)
        {
            return false;
        }

        if (runtimeApiCatalog.TryGetIcallOrIntrinsic(method, out _, out _))
        {
            return false;
        }

        return !method.IsConstructor || !runtimeApiCatalog.TryGetIcallOrIntrinsicNewobj(method, out _, out _);
    }

    private static bool IsIntrinsicAttribute(CustomAttribute attribute)
    {
        return attribute.TypeFullName == "System.Runtime.CompilerServices.IntrinsicAttribute" ||
            attribute.AttributeType.Name == "IntrinsicAttribute";
    }
}
