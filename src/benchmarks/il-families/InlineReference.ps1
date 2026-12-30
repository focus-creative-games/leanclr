# Expose the internal Mono Unsafe type only to the fixture compiler.
# LeanAOT and the runtime both use the original, unchanged mscorlib.
param([string]$Dnlib, [string]$Source, [string]$Target)
$ErrorActionPreference = 'Stop'
Add-Type -Path $Dnlib
$module = [dnlib.DotNet.ModuleDefMD]::Load($Source)
$module.Find('System.Runtime.CompilerServices.Unsafe', $false).Visibility = [dnlib.DotNet.TypeAttributes]::Public
$module.Write($Target)
