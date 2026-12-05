# Run from the repository root after building LeanAOT in Release.
$ErrorActionPreference = 'Stop'
Add-Type -Path out/dotnet/LeanAOT/Release/net8.0/dnlib.dll
$dest = 'out/mono-inventory'
New-Item -ItemType Directory -Force $dest | Out-Null
# Name-level candidates only. Overloads, conditional registration and behavior
# still require runtime verification. Preserve paths for manual review.
$bindings = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::Ordinal)
Get-ChildItem src/runtime/icalls,src/runtime/intrinsics -Recurse -Filter *.cpp | ForEach-Object {
    $source = $_
    $line = 0
    foreach ($entry in [IO.File]::ReadLines($source.FullName)) {
        $line++
        if ($entry -match '"([^" (]+::[^" (]+)') {
            $bindings[$Matches[1]] = "$($source.Directory.Name)/$($source.Name):$line"
        }
    }
}
$files = Get-ChildItem src/libraries/mono-4.5 -Recurse -Filter *.dll | Sort-Object FullName
$files | ForEach-Object {
    $file = $_
    $m = [dnlib.DotNet.ModuleDefMD]::Load($file.FullName)
    try {
        "assembly`t$($file.Name)`t$($m.Assembly.FullName)`t$((Get-FileHash $file.FullName).Hash)"
        foreach ($type in $m.GetTypes()) {
            foreach ($method in $type.Methods) {
                if ($method.IsInternalCall) {
                    $binding = $bindings["$($type.FullName)::$($method.Name)"]
                    if (!$binding) { $binding = 'unmatched' }
                    "icall`t$($file.Name)`t$($method.FullName)`t$binding"
                }
                if ($method.HasImplMap) { "import`t$($file.Name)`t$($method.FullName)`t$($method.ImplMap.Module.Name)`t$($method.ImplMap.Name)" }
            }
        }
    } finally { $m.Dispose() }
} | Set-Content "$dest/bcl.tsv" -Encoding utf8
git grep -nE 'static |thread_local|FIXME|TODO|NOT_IMPLEMENTED' -- src/runtime ':!src/runtime/3rd' > "$dest/state-and-stubs.txt"
git grep -niE 'write_barrier|memcpy|memmove|stfld|stind|stelem|cpobj|cpblk|exchange|static_fields' -- src/runtime src/leanaot ':!src/runtime/3rd' > "$dest/write-sites.txt"
Get-Content "$dest/bcl.tsv" | Group-Object { $_.Split("`t")[0] } | Select-Object Name, Count
