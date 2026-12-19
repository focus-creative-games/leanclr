using dnlib.DotNet.Emit;
using dnlib.DotNet;

// C# cannot spell return custom modifiers. Add ABI-neutral modopt wrappers to
// two real interface implementations; their declarations remain plain I4/U4.
string output = args[0] + ".modified";
using (var module = ModuleDefMD.Load(args[0]))
{
    var fixture = module.Types.Single(type => type.Name == "GenericFixtures");
    var modifier = new TypeRefUser(module, "System.Runtime.CompilerServices", "IsConst", module.CorLibTypes.AssemblyRef);
    foreach (string name in new[] { "IntegerReader", "UnsignedReader" })
    {
        var method = fixture.NestedTypes.Single(type => type.Name == name).Methods.Single(method => method.Name == "Read");
        method.MethodSig.RetType = new CModOptSig(modifier, method.MethodSig.RetType);
    }
    // Compile the private WaitHandle icall through its actual Mono signature.
    using var corlib = ModuleDefMD.Load(Path.Combine(Path.GetDirectoryName(args[0])!, "mscorlib.dll"));
    var target = corlib.Find("System.Threading.WaitHandle", false).Methods.Single(m => m.Name == "Wait_internal");
    var importer = new Importer(module);
    var probe = new MethodDefUser("DirectWait", importer.Import(target.MethodSig),
        MethodImplAttributes.IL, MethodAttributes.Static | MethodAttributes.Private) { Body = new CilBody() };
    fixture.Methods.Add(probe);
    foreach (var parameter in probe.Parameters)
        probe.Body.Instructions.Add(Instruction.Create(OpCodes.Ldarg, parameter));
    probe.Body.Instructions.Add(Instruction.Create(OpCodes.Call, importer.Import(target)));
    probe.Body.Instructions.Add(Instruction.Create(OpCodes.Ret));
    module.Write(output);
}
File.Move(output, args[0], true);
