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
    // Compile and link the non-public Mono internal calls without starting a worker.
    using var corlib = ModuleDefMD.Load(Path.Combine(Path.GetDirectoryName(args[0])!, "mscorlib.dll"));
    var probe = new MethodDefUser("DirectMonoCalls", MethodSig.CreateStatic(module.CorLibTypes.Void),
        MethodImplAttributes.IL, MethodAttributes.Static | MethodAttributes.Private) { Body = new CilBody() };
    fixture.Methods.Add(probe);
    var tracking = new Local(module.CorLibTypes.Boolean);
    probe.Body.Variables.Add(tracking);
    var il = probe.Body.Instructions;
    var importer = new Importer(module);
    foreach (string name in new[] { "InitializeVMTp", "NotifyWorkItemQueued", "NotifyWorkItemProgressNative",
                                    "NotifyWorkItemComplete", "RequestWorkerThread", "GetCurrentProcessId" })
    {
        var type = name == "GetCurrentProcessId" ? "Microsoft.Win32.NativeMethods" : "System.Threading.ThreadPool";
        var target = corlib.Find(type, false).Methods.Single(m => m.Name == name);
        if (name == "InitializeVMTp")
            il.Add(Instruction.Create(OpCodes.Ldloca, tracking));
        il.Add(Instruction.Create(OpCodes.Call, importer.Import(target)));
        if (target.ReturnType.ElementType != ElementType.Void)
            il.Add(Instruction.Create(OpCodes.Pop));
    }
    il.Add(Instruction.Create(OpCodes.Ret));
    module.Write(output);
}
File.Move(output, args[0], true);
