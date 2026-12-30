using dnlib.DotNet;
using dnlib.DotNet.Emit;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        // The caller already verified CoreLib identity and instrumentation policy. Match
        // the open signature as well as the concrete types, never just the method name.
        private bool TryEmitGenericIntrinsic(Instruction inst, MethodDetail method)
        {
            var def = method.MethodDef;
            if (method.Method is not MethodSpec spec || !def.HasGenericParameters || def.DeclaringType.HasGenericParameters ||
                def.DeclaringType.FindStaticConstructor() != null)
                return false;
            var types = spec.GenericInstMethodSig.GenericArguments;
            if (types.Count != def.GenericParameters.Count || types.Count is < 1 or > 2 ||
                types.Any(t => t.ContainsGenericParameter || t.ElementType is ElementType.ByRef or ElementType.Ptr or
                    ElementType.FnPtr or ElementType.TypedByRef or ElementType.Void))
                return false;

            var sig = def.MethodSig;
            var args = sig.Params;
            var ret = sig.RetType;
            var element = types[0];
            var stack = _curState.runStackDatas;
            int first = stack.Count - args.Count;
            if (first < 0) return false;
            string Arg(int i) => GetEvalVariableName(stack[first + i]);
            static bool Ref(TypeSig type, uint n = 0) => type is ByRefSig r && r.Next is GenericMVar v && v.Number == n;
            string expr;
            switch (def.DeclaringType.FullName)
            {
                case "System.Runtime.InteropServices.MemoryMarshal":
                    if (types.Count != 1 || def.Name != "GetReference" || !Ref(ret) || args.Count != 1 ||
                        args[0] is not GenericInstSig span || span.GenericArguments.Count != 1 ||
                        span.GenericArguments[0] is not GenericMVar { Number: 0 } ||
                        span.GenericType.TypeDefOrRef.ResolveTypeDef() is not TypeDef owner ||
                        owner.Name.String is not ("Span`1" or "ReadOnlySpan`1") || !IsRuntimeSpan(owner) ||
                        stack[first].type != EvalDataType.ValueType)
                        return false;
                    // Empty spans may point one past the end. Preserve the pointer exactly.
                    var reference = CreateEvalVariableFromTypeSig(method.RetType);
                    var dest = GetEvalVariableName(reference);
                    _bodyWriter.AddLine($"intptr_t {dest};");
                    _bodyWriter.AddLine($"static_assert(sizeof({Arg(0)}) == sizeof(leanclr::vm::RtReadOnlySpan<uint8_t>));");
                    _bodyWriter.AddLine($"std::memcpy(&{dest}, &{Arg(0)}, sizeof({dest}));");
                    Pop(1);
                    PushStack0(stack, reference);
                    return true;
                case "System.Runtime.CompilerServices.RuntimeHelpers":
                    if (types.Count != 1 || def.Name != "IsReferenceOrContainsReferences" || args.Count != 0 ||
                        ret.ElementType != ElementType.Boolean || (element.IsValueType && !IsInlineScalar(element)))
                        return false;
                    expr = element.IsValueType ? "0" : "1";
                    break;
                case "System.Runtime.CompilerServices.Unsafe":
                    string name = def.Name.String;
                    if (types.Count == 2)
                    {
                        if (name != "As" || args.Count != 1 || !Ref(args[0]) || !Ref(ret, 1)) return false;
                        expr = Arg(0);
                    }
                    else if (name is "ReadUnaligned" or "WriteUnaligned")
                    {
                        // Only plain numeric storage. Never memcpy managed references, padded structs or bool.
                        bool load = name == "ReadUnaligned";
                        if (!IsInlineScalar(element) || element.ElementType == ElementType.Boolean ||
                            !(load ? args.Count == 1 && ret is GenericMVar { Number: 0 } :
                                args.Count == 2 && args[1] is GenericMVar { Number: 0 } && ret.ElementType == ElementType.Void) ||
                            !(args[0] is PtrSig ptr && ptr.Next.ElementType == ElementType.Void ||
                              args[0] is ByRefSig byref && byref.Next.ElementType == ElementType.U1))
                            return false;
                        EmitInlineNullGuard(inst, stack[first]);
                        string storage = GetExactTypeName(element);
                        if (load)
                        {
                            var value = CreateEvalVariableFromTypeSig(method.RetType);
                            string id = GetEvalVariableName(value);
                            _bodyWriter.AddLine($"{storage} {id}_unaligned;");
                            _bodyWriter.AddLine($"std::memcpy(&{id}_unaligned, (const void*){Arg(0)}, sizeof({storage}));");
                            _bodyWriter.AddLine($"{GetTypeName(value)} {id} = ({GetTypeName(value)}){id}_unaligned;");
                            Pop(1);
                            PushStack0(stack, value);
                        }
                        else
                        {
                            _bodyWriter.BeginBlock();
                            _bodyWriter.AddLine($"{storage} data = ({storage}){Arg(1)};");
                            _bodyWriter.AddLine($"std::memcpy((void*){Arg(0)}, &data, sizeof(data));");
                            _bodyWriter.EndBlock();
                            Pop(2);
                        }
                        return true;
                    }
                    else if (name == "SizeOf" && args.Count == 0 && ret.ElementType == ElementType.I4 &&
                             TryGetSpanStride(element, out string size))
                        expr = $"(int32_t){size}";
                    else if (name == "AreSame" && args.Count == 2 && Ref(args[0]) && Ref(args[1]) && ret.ElementType == ElementType.Boolean)
                        expr = $"{Arg(0)} == {Arg(1)}";
                    else if (name == "ByteOffset" && args.Count == 2 && Ref(args[0]) && Ref(args[1]) && ret.ElementType == ElementType.I)
                        expr = $"(intptr_t)((uintptr_t){Arg(1)} - (uintptr_t){Arg(0)})";
                    else if (name == "AsRef" && args.Count == 1 && Ref(ret) &&
                             (Ref(args[0]) || args[0] is PtrSig p && p.Next.ElementType == ElementType.Void))
                        expr = Arg(0);
                    else if (args.Count == 2 && Ref(args[0]) && Ref(ret))
                    {
                        if (name == "AddByteOffset" && args[1].ElementType == ElementType.I)
                            expr = $"(intptr_t)((uintptr_t){Arg(0)} + (uintptr_t){Arg(1)})";
                        else if (name is "Add" or "Subtract" && args[1].ElementType is ElementType.I4 or ElementType.I &&
                                 TryGetSpanStride(element, out string stride))
                            expr = $"(intptr_t)((uintptr_t){Arg(0)} {(name == "Add" ? "+" : "-")} (uintptr_t)(intptr_t){Arg(1)} * {stride})";
                        else return false;
                    }
                    else return false;
                    break;
                default:
                    return false;
            }
            Pop(args.Count);
            var result = PushStack(method.RetType);
            _bodyWriter.AddLine($"{GetTypeName(result)} {GetEvalVariableName(result)} = {expr};");
            return true;
        }
    }
}
