param([string]$Dnlib, [string]$Source, [string]$Target)
$ErrorActionPreference = 'Stop'
Add-Type -Path $Dnlib
$module = [dnlib.DotNet.ModuleDefMD]::Load($Source)
$type = $module.Find("Benchmarks", $false)
$method = $type.FindMethod("PassIL")
$method.Body = [dnlib.DotNet.Emit.CilBody]::new()
$il = $method.Body.Instructions
$u32 = $module.CorLibTypes.UInt32.TypeDefOrRef
function New-FixtureInstruction($code, $operand = $null) {
    return [dnlib.DotNet.Emit.Instruction]::new([dnlib.DotNet.Emit.OpCodes]::$code, $operand)
}
function Add-FixtureInstruction($code, $operand = $null) {
    $il.Add((New-FixtureInstruction $code $operand))
}

# Keep a live value below every condition. Each successful test adds one.
Add-FixtureInstruction Ldarg_1
foreach ($op in 'Brtrue','Brfalse_S','Brfalse','Brtrue_S','Beq','Bne_Un_S','Beq_S','Bne_Un') {
    $taken = New-FixtureInstruction Ldc_I4_1
    $join = New-FixtureInstruction Add
    Add-FixtureInstruction Ldarg_1
    Add-FixtureInstruction Box $u32
    if ($op -match 'Beq|Bne') { Add-FixtureInstruction Ldnull }
    Add-FixtureInstruction $op $taken
    Add-FixtureInstruction Ldc_I4_0
    Add-FixtureInstruction Br_S $join
    $il.Add($taken)
    $il.Add($join)
}
foreach ($op in 'Ceq','Cgt_Un') {
    Add-FixtureInstruction Ldarg_1
    Add-FixtureInstruction Box $u32
    Add-FixtureInstruction Ldnull
    Add-FixtureInstruction $op
    Add-FixtureInstruction Add
}

# A second edge enters at brtrue, so the preceding box must survive.
$middle = New-FixtureInstruction Brtrue_S (New-FixtureInstruction Ldc_I4_1)
$boxPath = New-FixtureInstruction Ldarg_1
$join = New-FixtureInstruction Add
Add-FixtureInstruction Ldarg_0
Add-FixtureInstruction Ldc_I4_1
Add-FixtureInstruction And
Add-FixtureInstruction Brtrue_S $boxPath
Add-FixtureInstruction Ldnull
Add-FixtureInstruction Br_S $middle
$il.Add($boxPath)
Add-FixtureInstruction Box $u32
$il.Add($middle)
Add-FixtureInstruction Ldc_I4_0
Add-FixtureInstruction Br_S $join
$il.Add($middle.Operand)
$il.Add($join)
Add-FixtureInstruction Ldarg_1
Add-FixtureInstruction Box $u32
Add-FixtureInstruction Dup
Add-FixtureInstruction Ceq
Add-FixtureInstruction Add
Add-FixtureInstruction Ret

# Use the real token with a user-defined, identically named method.
$edges = $type.FindMethod("PassEdges").Body.Instructions
for ($i=1; $i -lt $edges.Count; ++$i) {
    if ($edges[$i].Operand -is [dnlib.DotNet.IMethod] -and $edges[$i].Operand.Name -eq 'GetTypeFromHandle' -and $edges[$i].Operand.DeclaringType.Name -eq 'Fake') {
        if ($edges[$i-3].OpCode.Code -ne 'Ldtoken') { throw 'Unexpected CSC handle sequence' }
        $edges.RemoveAt($i-1)
        $edges.RemoveAt($i-2)
        break
    }
}
$module.Write($Target)
$module.Dispose()
