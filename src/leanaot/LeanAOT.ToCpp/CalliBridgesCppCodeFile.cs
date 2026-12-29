using dnlib.DotNet;
using dnlib.DotNet.Emit;
using LeanAOT.Core;
using LeanAOT.GenerationPlan;
using System.Text;
using System.Text.Json;

namespace LeanAOT.ToCpp;

// Scans IL independently of method-body selection, including excluded methods.
// One table belongs to the whole generation rather than any defining assembly.
sealed class CalliBridgesCppCodeFile
{
    record Abi(int Kind, string Cpp, TypeDetail Detail = null, List<(FieldDetail Field, Abi Type)> Fields = null)
    {
        public string Key => Kind == 17 ? "s" + Cpp : Kind.ToString();
    }
    record Bridge(Abi Ret, List<Abi> Args) { public string Key => "1:" + Ret.Key + "(" + string.Join(",", Args.Select(a => a.Key)) + ")"; }
    readonly SortedDictionary<string, Bridge> bridges = new(StringComparer.Ordinal);
    readonly List<object> sites = new();
    static Abi Type(TypeSig type, bool ret = false)
    {
        if (type is ModifierSig)
        {
            var raw = type;
            while (raw is CModReqdSig m && m.Modifier.FullName is ("System.Runtime.InteropServices.InAttribute" or "System.Runtime.InteropServices.OutAttribute")) raw = raw.Next;
            if (raw.ElementType == ElementType.ByRef) type = raw;
        }
        if (type == null || type is ModifierSig || type is PinnedSig) throw new NotSupportedException("type-modifier");
        if (type.ElementType == ElementType.ByRef)
        {
            var payload = Type(type.Next); if (payload.Kind is 2 or 3) throw new NotSupportedException("byref-bool-char-marshalling"); return new Abi(15, "void*");
        }
        if (type.ElementType == ElementType.Ptr || type.ElementType == ElementType.I || type.ElementType == ElementType.U) return new Abi(15, "void*");
        if (type.ElementType == ElementType.ValueType && type.ToTypeDefOrRef().ResolveTypeDef() is { IsEnum: true } e)
            return Type(e.Fields.First(f => !f.IsStatic).FieldType);
        if (type.ElementType is ElementType.ValueType or ElementType.GenericInst)
        {
            if (!CalliPolicy.Type(type)) throw new NotSupportedException("non-blittable-struct:" + type.FullName);
            var detail = GlobalServices.Inst.MetadataService.GetTypeDetail(type.ToTypeDefOrRef());
            return new Abi(17, detail.InstanceTypeName, detail, detail.InstanceFieldsExcludeParent.Select(f => (f, Type(f.Type))).ToList());
        }
        return type.ElementType switch
        {
            ElementType.Void when ret => new Abi(1, "void"),
            ElementType.Boolean => new Abi(2, "int32_t"),
            ElementType.Char => new Abi(3, "uint8_t"),
            ElementType.I1 => new Abi(4, "int8_t"),
            ElementType.U1 => new Abi(5, "uint8_t"),
            ElementType.I2 => new Abi(6, "int16_t"),
            ElementType.U2 => new Abi(7, "uint16_t"),
            ElementType.I4 => new Abi(8, "int32_t"),
            ElementType.U4 => new Abi(9, "uint32_t"),
            ElementType.I8 => new Abi(10, "int64_t"),
            ElementType.U8 => new Abi(11, "uint64_t"),
            ElementType.R4 => new Abi(12, "float"),
            ElementType.R8 => new Abi(13, "double"),
            _ => throw new NotSupportedException("unsupported-ABI-type:" + type.FullName)
        };
    }
    static Bridge Parse(MethodSig sig)
    {
        int conv = (byte)sig.CallingConvention & 15;
        if (((byte)sig.CallingConvention & 0xf0) != 0 || sig.GenParamCount != 0 || sig.Params.Count > 256 || sig.ParamsAfterSentinel?.Count > 0)
            throw new NotSupportedException("unmanaged-signature-flags");
        var ret = sig.RetType;
        if (conv == 9)
        {
            int specified = 0;
            while (ret is ModifierSig modifier)
            {
                string name = modifier.Modifier.FullName;
                int c = name == "System.Runtime.CompilerServices.CallConvCdecl" ? 1 : name == "System.Runtime.CompilerServices.CallConvStdcall" ? 2 : 0;
                if (modifier is CModReqdSig || c == 0 || specified != 0) throw new NotSupportedException("unsupported-callconv-modifier:" + name);
                specified = c; ret = ret.Next;
            }
        }
        else if (conv != 1 && conv != 2) throw new NotSupportedException("unsupported-native-convention");
        return new Bridge(Type(ret, true), sig.Params.Select(p => Type(p)).ToList());
    }
    int dependentSites;
    int instanceCount;
    int maxDepth;

    static bool IsNative(Instruction instruction) =>
        instruction.OpCode.Code == Code.Calli && ((byte)((MethodSig)instruction.Operand).CallingConvention & 15) != 0;

    void Record(MethodDef method, Instruction instruction, GenericArgumentContext context = null)
    {
        var sig = (MethodSig)instruction.Operand;
        try
        {
            if (context != null) sig = MetaUtil.InflateMethodSig(sig, context);
            var bridge = Parse(sig);
            bridges.TryAdd(bridge.Key, bridge);
            sites.Add(new { method = method.FullName, offset = instruction.Offset, signature = bridge.Key, status = "generated" });
        }
        catch (NotSupportedException e)
        {
            sites.Add(new { method = method.FullName, offset = instruction.Offset, signature = sig.ToString(), status = e.Message });
        }
    }

    // A closed signature needs one bridge even if its enclosing method is never AOT compiled.
    // Only sites mentioning !n or !!n need a context. Avoid building a call graph in the common case.
    void Collect(Manifest manifest)
    {
        var inputs = manifest.AssemblyPlans.Values.Select(p => p.Module).ToHashSet();
        var external = manifest.GenericMethodPlans.Select(p => p.Method.ResolveMethodDef())
            .Where(m => m?.Body != null && !inputs.Contains(m.Module)).ToHashSet();
        var dependencies = new Queue<MethodDef>(external);
        var templates = new Dictionary<MethodDef, List<Instruction>>();

        void Inspect(MethodDef method, bool input)
        {
            if (method?.Body == null) return;
            foreach (var instruction in method.Body.Instructions)
            {
                if (IsNative(instruction))
                {
                    if (!((MethodSig)instruction.Operand).ContainsGenericParameter)
                        Record(method, instruction);
                    else
                    {
                        if (!templates.TryGetValue(method, out var list)) templates.Add(method, list = new());
                        list.Add(instruction);
                        dependentSites++;
                    }
                }
                // A closed generic call can target an interpreted method in a dependency outside -a.
                // Local TypeDefs are already covered by the input scan.
                else if (instruction.Operand is IMemberRef member && (member.IsMethod || member.IsField) &&
                         (member is MethodSpec || member.DeclaringType is TypeSpec))
                {
                    var owner = member.DeclaringType;
                    if (owner is TypeSpec spec) owner = spec.TypeSig.ToGenericInstSig()?.GenericType.TypeDefOrRef;
                    if (owner == null || (input && owner is TypeDef)) continue;
                    var target = member is IMethod m && m.IsMethod ? m.ResolveMethodDef() :
                        member is IField f && f.IsField ? owner.ResolveTypeDef()?.FindStaticConstructor() : null;
                    if (target != null && !inputs.Contains(target.Module) && target.Body != null && external.Add(target))
                        dependencies.Enqueue(target);
                }
            }
        }

        foreach (var module in inputs)
            foreach (var type in module.GetTypes())
                foreach (var method in type.Methods) Inspect(method, true);
        // A dependency can forward T through multiple helpers. Walk each referenced definition
        // once, without instantiating it or retaining caller edges for fixed signatures.
        while (dependencies.TryDequeue(out var dependency)) Inspect(dependency, false);
        if (templates.Count != 0) Expand(inputs, external, manifest, templates);
    }

    void Expand(HashSet<ModuleDef> inputs, HashSet<MethodDef> external, Manifest manifest,
        Dictionary<MethodDef, List<Instruction>> templates)
    {
        var config = GlobalServices.Inst.Config;
        var callers = new Dictionary<IMemberDef, HashSet<MethodDef>>();
        var relevant = new HashSet<IMemberDef>();
        var pending = new Queue<IMemberDef>();
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var closedClasses = new HashSet<string>(StringComparer.Ordinal);
        var queue = new Queue<(MethodDef Method, GenericArgumentContext Context, int Depth)>();

        IEnumerable<MethodDef> Methods()
        {
            foreach (var module in inputs)
                foreach (var type in module.GetTypes())
                    foreach (var method in type.Methods)
                        if (method.HasBody) yield return method;
            foreach (var method in external) yield return method;
        }

        // Only open edges propagate a caller's type arguments. A closed call is an independent
        // root, even in an open generic body. Type nodes avoid connecting every pair of siblings.
        void Link(IMemberDef target, MethodDef caller)
        {
            if (target == null) return;
            if (!callers.TryGetValue(target, out var parents)) callers.Add(target, parents = new());
            parents.Add(caller);
        }

        foreach (var method in Methods())
        {
            if (!method.HasGenericParameters && !method.DeclaringType.HasGenericParameters) continue;
            foreach (var instruction in method.Body.Instructions)
            {
                if (instruction.Operand is not IMemberRef member || !(member.IsMethod || member.IsField)) continue;
                var owner = member.DeclaringType;
                bool openType = owner is TypeDef def ? def.HasGenericParameters : owner is TypeSpec spec && spec.ContainsGenericParameter;
                if (openType) Link(owner.ResolveTypeDef(), method);
                if (member is IMethod target && target.IsMethod &&
                    (openType || target is MethodSpec ms && ms.GenericInstMethodSig.ContainsGenericParameter))
                    Link(target.ResolveMethodDef(), method);
            }
        }

        void Mark(IMemberDef target)
        {
            if (relevant.Add(target)) pending.Enqueue(target);
        }
        foreach (var method in templates.Keys) Mark(method);
        while (pending.TryDequeue(out var target))
        {
            if (target is MethodDef method && !method.HasGenericParameters && method.DeclaringType.HasGenericParameters)
                Mark(method.DeclaringType);
            if (callers.TryGetValue(target, out var parents))
                foreach (var parent in parents) Mark(parent);
        }

        void Consider(IMethod candidate, int depth)
        {
            var method = candidate.ResolveMethodDef();
            if (method == null || !relevant.Contains(method)) return;
            var context = MetaUtil.GetMethodGenericArgumentContext(candidate);
            if (!context.ContainsGenericArguments ||
                (context.typeArgsStack?.Count ?? 0) != method.DeclaringType.GenericParameters.Count ||
                (context.methodArgsStack?.Count ?? 0) != method.GenericParameters.Count ||
                context.typeArgsStack?.Any(t => t.ContainsGenericParameter) == true ||
                context.methodArgsStack?.Any(t => t.ContainsGenericParameter) == true) return;
            if (!seen.Add(Manifest.GenericInstanceKey(candidate))) return;
            if (depth > config.CalliMaxGenericDepth || seen.Count > config.CalliMaxGenericInstances)
            {
                string limit = depth > config.CalliMaxGenericDepth ? "--calli-max-generic-depth" : "--calli-max-generic-instances";
                throw new InvalidOperationException($"Native calli signature scan exceeded {limit} at {candidate.FullName} " +
                    $"(depth {depth}/{config.CalliMaxGenericDepth}, instances {seen.Count}/{config.CalliMaxGenericInstances}).");
            }
            maxDepth = Math.Max(maxDepth, depth);
            queue.Enqueue((method, context, depth));
        }

        // A constructed type may expose virtual methods or a static constructor via just a field access.
        void ConsiderType(ITypeDefOrRef owner, GenericArgumentContext context, int depth)
        {
            if (owner is not TypeSpec { TypeSig: GenericInstSig } && owner is not TypeDef { HasGenericParameters: true }) return;
            var type = owner.ResolveTypeDef();
            if (type == null || !relevant.Contains(type)) return;
            TypeSig bound = owner.ToTypeSig();
            if (owner is TypeDef && context?.typeArgsStack != null)
                bound = new GenericInstSig((ClassOrValueTypeSig)bound, context.typeArgsStack);
            else if (context != null) bound = MetaUtil.Inflate(bound, context);
            if (bound is not GenericInstSig gi || gi.ContainsGenericParameter || !closedClasses.Add(Manifest.TypeIdentityKey(gi))) return;
            var typeContext = new GenericArgumentContext(gi.GenericArguments, null);
            foreach (var member in type.Methods)
                if (!member.HasGenericParameters && relevant.Contains(member))
                    Consider(MetaUtil.BindMethod(member, typeContext), depth);
        }

        void Follow(MethodDef method, GenericArgumentContext context, int depth)
        {
            foreach (var instruction in method.Body.Instructions)
            {
                if (instruction.Operand is not IMemberRef member || !(member.IsMethod || member.IsField)) continue;
                if (member is IMethod target && target.IsMethod && (target is MethodSpec || target.DeclaringType is TypeSpec))
                {
                    var def = target.ResolveMethodDef();
                    if (def != null && relevant.Contains(def)) Consider(context == null ? target : MetaUtil.BindMethod(target, context), depth);
                }
                ConsiderType(member.DeclaringType, context, depth);
            }
        }

        foreach (var plan in manifest.GenericMethodPlans)
        {
            Consider(plan.Method, 0);
            ConsiderType(plan.Method.DeclaringType, null, 0);
        }
        foreach (var method in Methods()) Follow(method, null, 1);
        while (queue.TryDequeue(out var item))
        {
            if (templates.TryGetValue(item.Method, out var list))
                foreach (var site in list) Record(item.Method, site, item.Context);
            Follow(item.Method, item.Context, item.Depth + 1);
        }
        instanceCount = seen.Count;
    }

    public void Generate(string directory, Manifest manifest)
    {
        Collect(manifest);
        var writer = new CodeWriter(Path.Combine(directory, "calli_bridge_types.h"));
        var declarations = new ForwardDeclaration(writer.CreateThunkCollection("types"));
        declarations.AddInclude(ConstStrings.CodegenCommonHeaderFileName);
        var text = new StringBuilder("#include \"calli_bridge_types.h\"\nusing namespace leanclr;\n");
        var emitted = new HashSet<string>();
        void EmitType(Abi t)
        {
            if (!emitted.Add(t.Key)) return;
            if (t.Fields != null) foreach (var f in t.Fields) EmitType(f.Type);
            if (t.Detail != null)
            {
                declarations.AddTypeForwardDefine(t.Detail.TypeSig);
                text.AppendLine($"static const metadata::RtCalliAbiField fields_{t.Key}[] = {{ {string.Join(", ", t.Fields.Select(f => $"{{offsetof({t.Cpp}, {f.Field.Name}), &type_{f.Type.Key}}}"))} }};");
            }
            text.AppendLine($"static const metadata::RtCalliAbiType type_{t.Key} = {{ {t.Kind}, {(t.Kind == 1 ? "0" : $"sizeof({t.Cpp})")}, {(t.Kind == 1 ? "1" : $"alignof({t.Cpp})")}, {(t.Detail == null ? "nullptr" : "fields_" + t.Key)}, {t.Fields?.Count ?? 0} }};");
        }
        foreach (var bridge in bridges.Values) foreach (var type in bridge.Args.Prepend(bridge.Ret)) EmitType(type);
        writer.Save();
        int n = 0;
        foreach (var b in bridges.Values)
        {
            if (b.Ret.Kind == 3 || b.Args.Any(a => a.Kind == 3)) text.AppendLine("#if LEANCLR_PLATFORM_WIN");
            text.AppendLine($"static void bridge_{n}(void* target, interp::RtStackObject* args, interp::RtStackObject* ret) {{");
            text.AppendLine($"using Fn = {b.Ret.Cpp} (LEANCLR_PINVOKE_CALL_CDECL *)({string.Join(", ", b.Args.Select(a => a.Cpp))});");
            string offset = "0";
            for (int i = 0; i < b.Args.Count; ++i)
            {
                string read = $"codegen::get_eval_stack_value_as_type<{(b.Args[i].Kind == 2 ? "int32_t" : b.Args[i].Kind == 3 ? "uint16_t" : b.Args[i].Cpp)}>(args + {offset})";
                if (b.Args[i].Kind == 2) read = $"({read} != 0)";
                if (b.Args[i].Kind == 3) read = $"vm::Calli::char_to_native({read})";
                if (b.Args[i].Kind == 17) text.AppendLine($"{b.Args[i].Cpp} a{i}{{}}; std::memcpy(&a{i}, args + {offset}, sizeof(a{i}));");
                else text.AppendLine($"{b.Args[i].Cpp} a{i} = {read};");
                offset += $" + codegen::get_stack_object_size_for_type<{b.Args[i].Cpp}>()";
            }
            string call = $"reinterpret_cast<Fn>(target)({string.Join(", ", Enumerable.Range(0, b.Args.Count).Select(i => $"a{i}"))})";
            string result = b.Ret.Kind == 2 ? $"bool value = {call} != 0" : b.Ret.Kind == 3 ? $"uint16_t value = vm::Calli::char_from_native({call})" : $"auto value = {call}";
            text.AppendLine(b.Ret.Kind == 1 ? $"{call};" : $"{result}; codegen::expand_argument_to_eval_stack(value, ret);");
            text.AppendLine("}");
            if (b.Args.Count > 0) text.AppendLine($"static const metadata::RtCalliAbiType* args_{n}[] = {{ {string.Join(", ", b.Args.Select(a => "&type_" + a.Key))} }};");
            if (b.Ret.Kind == 3 || b.Args.Any(a => a.Kind == 3)) text.AppendLine("#endif");
            ++n;
        }
        text.AppendLine("extern const metadata::RtCalliBridge g_calli_bridges[] = {"); n = 0;
        foreach (var b in bridges.Values)
        {
            bool ansi = b.Ret.Kind == 3 || b.Args.Any(a => a.Kind == 3);
            if (ansi) text.AppendLine("#if LEANCLR_PLATFORM_WIN");
            text.AppendLine($"{{ 1, &type_{b.Ret.Key}, {(b.Args.Count > 0 ? $"args_{n}" : "nullptr")}, {b.Args.Count}, bridge_{n++}, \"{b.Key}\" }},");
            if (ansi) text.AppendLine("#endif");
        }
        text.AppendLine("{} };\nextern const uint32_t g_calli_bridge_count = sizeof(g_calli_bridges) / sizeof(g_calli_bridges[0]) - 1;");
        File.WriteAllText(Path.Combine(directory, "calli_bridges.cpp"), text.ToString());
        File.WriteAllText(Path.Combine(directory, "calli_bridges.json"), JsonSerializer.Serialize(new
        {
            bridge_count = bridges.Count,
            dependent_sites = dependentSites,
            generic_instances = instanceCount,
            max_depth = maxDepth,
            sites
        }, new JsonSerializerOptions { WriteIndented = true }));
    }
}