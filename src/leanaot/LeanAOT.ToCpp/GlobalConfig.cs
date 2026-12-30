using System.Collections.Generic;

namespace LeanAOT.ToCpp
{
    public class GlobalConfig
    {
        public bool CalliBridgesOnly { get; set; }
        public int CalliMaxGenericInstances { get; set; } = 2048;
        public int CalliMaxGenericDepth { get; set; } = 32;
        public int MaxCodeSizeOfCppFile { get; set; } = 1024 * 1024 * 5; // 5 MB

        /// <summary>
        /// Options parsed from IL2CPP-compatible command line (reserved for future codegen / diagnostics).
        /// </summary>
        public bool ConvertToCpp { get; set; }

        public bool EnableAnalytics { get; set; }

        public bool EmitNullChecks { get; set; }
        public bool LightweightAotReturns { get; set; }
        public bool PackedInt32AotReturns { get; set; }
        public bool StatusOutAotReturns { get; set; }
        public bool ShareReferenceGenerics { get; set; }
        public bool DisableBoxNullFolding { get; set; }
        public bool DisableTypeOfFusion { get; set; }
        public bool DisableInlineCalls { get; set; }
        internal Guid? InlineCoreLibMvid { get; set; }
        public int DiagnosticsLevel { get; set; }
        public string DiagnosticsFilter { get; set; }
        public int DiagnosticBodies { get; internal set; }
        public int DiagnosticSplitBodies { get; internal set; }
        public bool CompactDiagnostics { get; set; }
        public int DiagnosticSites { get; internal set; }
        public int DiagnosticOmitted { get; internal set; }
        public InstructionOptimizationStats InstructionOptimizations { get; } = new();

        public bool InterfaceCallCache { get; set; }
        public int InterfaceCallCacheEntries { get; set; } = 1;
        public bool ProfiledInterfaceCaches { get; set; }
        public LeanAOT.GenerationPlan.PgoMethodIncludeIndex PgoIncludeIndex { get; set; }
        public List<object> InterfaceCacheDecisions { get; } = new List<object>();

        public bool EnableArrayBoundsCheck { get; set; }

        public bool EmitMethodMap { get; set; }

        public bool EmitSourceMapping { get; set; }

        public bool UseSlimMetaFileFormat { get; set; }

        public string GenericsOption { get; set; }

        public string DotnetProfile { get; set; }

        public int? IncrementalGCTimeSlice { get; set; }

        public bool ProfilerReport { get; set; }

        public string ProfilerOutputFile { get; set; }

        public bool PrintCommandLine { get; set; }

        public string SymbolsFolder { get; set; }

        public string DataFolder { get; set; }

        public string MapFileParser { get; set; }

        public string BaseLibDirectory { get; set; }

        public bool AvoidDynamicLibraryCopy { get; set; }

        public string StatsOutputDir { get; set; }

        public string CompilerFlags { get; set; }

        /// <summary>
        /// verify aot type instance-static size and instance-static field offsets are exactly same as in runtime.
        /// </summary>
        public bool EnableLayoutValidation { get; set; }


        /// <summary>
        /// emit null check before calling instance method. this behavior is same as il2cpp, but it is not in coreclr and mono.
        /// if we check null before calling instance method, we can avoid null check to this pointer in the called method.
        /// </summary>
        public bool EmitNullCheckBeforeCallInstanceMethod { get; set;} = true;

        public bool EnableProfileInstrumentation { get; set; }

        /// <summary>
        /// LeanAOT-only: paths to <c>aot.xml</c> rule files (CLI order). Empty when unset.
        /// </summary>
        public List<string> AotMethodRuleFiles { get; set; } = new List<string>();

        /// <summary>
        /// LeanAOT-only: paths to PGO exact-include rule files (CLI order). Empty when unset.
        /// </summary>
        public List<string> PgoRuleFiles { get; set; } = new List<string>();

        /// <summary>
        /// LeanAOT-only: assembly short names (same as <c>-a</c>) omitted from <c>global-metadata.dat</c> COPH only; case-insensitive keys, stored as first-seen spelling.
        /// </summary>
        public List<string> AssembliesExcludedFromGlobalMetadata { get; set; } = new List<string>();

        public bool MayThrowExceptionInIcall { get; set; }

        /// <summary>
        /// LeanAOT-only: Unity editor version from <c>--leanaot-unity-version</c>; null when unset.
        /// </summary>
        public string UnityVersion { get; set; }

        /// <summary>
        /// LeanAOT-only: flat copy of managed assemblies for stripped duplicate staging (<c>--leanaot-managed-stripped-duplicate_path</c>).
        /// </summary>
        public string ManagedStrippedDuplicatePath { get; set; }
    }
}
