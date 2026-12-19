using dnlib.DotNet;
using dnlib.DotNet.Emit;
using LeanAOT.Core;
using System.Text.Json;

// Emit call sites using the real BCL signatures, including private internal calls.
// Probes are compiled but never executed (some methods require a live host).
var root = args[0];
var output = args[1];
var names = File.ReadAllLines(Path.Combine(output, "targets.txt")).ToHashSet();
var owners = names.Select(n => n.Split('(')[0]).ToHashSet();
var found = new Dictionary<string, string>();
var core = args[2];
using var module = new ModuleDefUser("DirectCalls.dll", Guid.NewGuid(),
    new AssemblyRefUser(core, new Version(core == "mscorlib" ? 4 : 10, 0, 0, 0))) { Kind = ModuleKind.Dll };
new AssemblyDefUser("DirectCalls", new Version(1, 0)).Modules.Add(module);
var probes = new TypeDefUser("Tests", "DirectCalls", module.CorLibTypes.Object.TypeDefOrRef);
module.Types.Add(probes);
var importer = new Importer(module);
foreach (var library in args.Skip(2))
{
    using var source = ModuleDefMD.Load(Path.Combine(root, library + ".dll"));
    foreach (var type in source.GetTypes().Where(t => !t.HasGenericParameters))
    foreach (var method in type.Methods.Where(m => !m.HasGenericParameters))
    {
        string brief = $"{type.FullName}::{method.Name}";
        if (!owners.Contains(brief)) continue;
        string name = NameUtil.GetICallFullMethodName(method);
        if (!names.Contains(name) && !names.Contains(brief)) continue;
        if (found.ContainsKey(name)) continue;
        var parameters = method.Parameters.Select(p => importer.Import(p.Type)).ToArray();
        string id = "Probe" + found.Count;
        var signature = MethodSig.CreateStatic(importer.Import(method.ReturnType), parameters);
        var probe = new MethodDefUser(id, signature, MethodImplAttributes.IL,
            MethodAttributes.Static | MethodAttributes.Public) { Body = new CilBody() };
        probes.Methods.Add(probe);
        foreach (var parameter in probe.Parameters)
            probe.Body.Instructions.Add(Instruction.Create(OpCodes.Ldarg, parameter));
        probe.Body.Instructions.Add(Instruction.Create(OpCodes.Call, importer.Import(method)));
        probe.Body.Instructions.Add(Instruction.Create(OpCodes.Ret));
        found[name] = id;
    }
}
module.Write(Path.Combine(output, "DirectCalls.dll"));
File.WriteAllText(Path.Combine(output, "probes.json"), JsonSerializer.Serialize(found));
Console.WriteLine($"Generated {found.Count} direct call probes");
