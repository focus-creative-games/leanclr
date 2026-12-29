param(
    [Parameter(Mandatory)][string]$BuildRoot,
    [Parameter(Mandatory)][string]$RuntimeDir,
    [Parameter(Mandatory)][string]$Profile,
    [Parameter(Mandatory)][string]$Aot
)
$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $false
New-Item -ItemType Directory -Force $BuildRoot | Out-Null
$sdk = dotnet --list-sdks | ForEach-Object {
    if ($_ -match '^(10\.\S+) \[(.+)\]$') { Join-Path $Matches[2] "$($Matches[1])/Roslyn/bincore/csc.dll" }
} | Select-Object -Last 1
if (-not $sdk) { throw ".NET 10 SDK is required" }
$core = if ($Profile -eq "mono-4.5") { "mscorlib" } else { "System.Private.CoreLib" }
function Build-Probe([string]$Name, [string]$Source, [string[]]$References = @()) {
    Set-Content "$BuildRoot/$Name.cs" $Source
    & dotnet $sdk -nologo -unsafe -optimize+ -target:library -nostdlib "-r:$RuntimeDir/$core.dll" @References "-out:$BuildRoot/$Name.dll" "$BuildRoot/$Name.cs"
    if ($LASTEXITCODE) { throw "Could not compile $Name" }
}

# Grow's closed call target and fixed signature must not make its recursive edge relevant.
Build-Probe Fixed @'
public static unsafe class Fixed {
    public static int Root(void* p) => Grow<uint>(p, 4);
    public static int Grow<T>(void* p, int n) => n == 0
        ? ((delegate* unmanaged[Cdecl]<int, int>)p)(1) : Grow<T[]>(p, n - 1);
    public static T Managed<T>(void* p) => ((delegate* managed<T>)p)();
}
'@
Build-Probe External @'
public static unsafe class External {
    public static T Forward<T>(void* p) where T : unmanaged => Leaf<T>(p);
    public static T Leaf<T>(void* p) where T : unmanaged => ((delegate* unmanaged[Cdecl]<T>)p)();
}
'@
Build-Probe Mixed @'
public static unsafe class Mixed {
    public static ulong Root(void* p) => Grow<uint>(p, 4) + Wrap<ulong>(p) + Wrap<ulong>(p);
    public static uint Grow<T>(void* p, int n) => n == 0 ? External.Leaf<uint>(p) : Grow<T[]>(p, n - 1);
    public static T Wrap<T>(void* p) where T : unmanaged {
        ((delegate* unmanaged[Cdecl]<int, int>)p)(1);
        return External.Forward<T>(p);
    }
}
'@ @("-r:$BuildRoot/External.dll")
Build-Probe Recursive @'
public struct Pair<T> where T : unmanaged { public T Value; }
public static unsafe class Recursive {
    public static uint Root(void* p) => Grow<uint>(p, 4);
    public static T Grow<T>(void* p, int n) where T : unmanaged {
        if (n > 0) Grow<Pair<T>>(p, n - 1);
        return ((delegate* unmanaged[Cdecl]<T>)p)();
    }
}
'@
Build-Probe Fields @'
public unsafe class Holder<T> where T : unmanaged {
    public static T Value;
    static Holder() { Value = ((delegate* unmanaged[Cdecl]<T>)(void*)1)(); }
    public virtual void Invoke(void* p) => ((delegate* unmanaged[Cdecl]<T, void>)p)(Value);
}
public static class Fields {
    public static uint Root() => Read<uint>();
    public static T Read<T>() where T : unmanaged => Holder<T>.Value;
}
'@

function Invoke-Census([string]$Name, [int]$Instances, [int]$Depth, [string]$ExpectedError) {
    $out = "$BuildRoot/$Name-$Instances-$Depth"
    & dotnet $Aot --leanaot-runtime-api-profile $Profile -d $BuildRoot -d $RuntimeDir -a $Name -o $out `
        --calli-bridges-only --leanaot-max-generic-instances 0 `
        "--calli-max-generic-instances=$Instances" "--calli-max-generic-depth=$Depth" > "$out.log" 2>&1
    if ($ExpectedError) {
        if (-not $LASTEXITCODE -or !(Select-String -Path "$out.log" -SimpleMatch $ExpectedError -Quiet)) {
            throw "Expected $ExpectedError in $out.log"
        }
        return
    }
    if ($LASTEXITCODE) { throw (Get-Content "$out.log" -Raw) }
    Get-Content "$out/calli_bridges.json" -Raw | ConvertFrom-Json
}

$fixed = Invoke-Census Fixed 0 0
if ($fixed.dependent_sites -ne 0 -or $fixed.generic_instances -ne 0 -or $fixed.sites.Count -ne 1 -or
    $fixed.sites[0].signature -ne "1:8(8)") { throw "Fixed and managed signatures were not isolated" }
$mixed = Invoke-Census Mixed 4 3
if ($mixed.dependent_sites -ne 1 -or $mixed.max_depth -ne 3 -or $mixed.generic_instances -ne 4 -or
    $mixed.bridge_count -ne 3 -or ($mixed.sites.signature | Sort-Object) -join "," -ne "1:11(),1:8(8),1:9()") {
    throw "Closed roots, deduplication or external return-type substitution failed"
}
$fields = Invoke-Census Fields 3 2
if ($fields.generic_instances -ne 3 -or $fields.bridge_count -ne 2 -or
    "1:9()" -notin $fields.sites.signature -or "1:1(9)" -notin $fields.sites.signature) { throw "Field-only generic type discovery failed" }
Invoke-Census Mixed 3 3 "exceeded --calli-max-generic-instances"
Invoke-Census Mixed 4 2 "exceeded --calli-max-generic-depth"
Invoke-Census Mixed 0 0 "exceeded --calli-max-generic-depth"
Invoke-Census Recursive 5 2 "exceeded --calli-max-generic-depth"
Invoke-Census Recursive 2 5 "exceeded --calli-max-generic-instances"
Invoke-Census Fixed -1 0 "must be non-negative"
Invoke-Census Fixed 0 -1 "must be non-negative"
Write-Host "Native calli census checks passed ($Profile)"
