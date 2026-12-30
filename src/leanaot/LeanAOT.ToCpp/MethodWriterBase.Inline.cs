using dnlib.DotNet;
using dnlib.DotNet.Emit;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        // Match complete bodies before writing anything. Only these expressions are known
        // to be free of safepoints. Keep evaluation, EH handoff and every slow call in the caller.
        private bool TryEmitInlineCall(Instruction inst, IMethod operand)
        {
            if (_globalConfig.DisableInlineCalls || _globalConfig.EnableProfileInstrumentation ||
                _globalConfig.DiagnosticsLevel != 0 || _curPrefixs is not (PrefixFlags.None or PrefixFlags.Constrained))
                return false;

            var method = _metadataService.GetMethodDetail(operand);
            var def = method.MethodDef;
            if (def == null || def.IsConstructor || (method.IsVoidReturn && def.Name != "WriteUnaligned") ||
                method.RetType.ContainsGenericParameter)
                return false;
            bool constrained = _curPrefixs == PrefixFlags.Constrained;
            if (constrained)
            {
                if (inst.OpCode.Code != Code.Callvirt || !TryGetInlineReceiver(method, out method))
                    return false;
                def = method.MethodDef;
            }
            else if (inst.OpCode.Code == Code.Callvirt && !method.IsNotVirtualOrSealed)
                return false;

            if ((def.ImplAttributes & (MethodImplAttributes.NoInlining | MethodImplAttributes.NoOptimization |
                                      MethodImplAttributes.Synchronized)) != 0 || def.IsPinvokeImpl ||
                def.CallingConvention == CallingConvention.VarArg || def.IsAbstract || def.IsRuntime || def.IsInternalCall)
                return false;

            var owner = def.DeclaringType;
            bool core = def.Module == _corlibTypes.Object.TypeDefOrRef.ResolveTypeDef()?.Module &&
                        def.Module.Name == (IsNet10Profile ? "System.Private.CoreLib.dll" : "mscorlib.dll");
            if (core && (def.Module.Mvid == null || def.Module.Mvid == Guid.Empty))
                return false;
            if (core && method.IsStatic && !constrained && TryEmitGenericIntrinsic(inst, method))
            {
                _globalConfig.InlineCoreLibMvid = def.Module.Mvid;
                _globalConfig.InstructionOptimizations.InlineIntrinsics++;
                return true;
            }

            // Never pull in an unselected application dependency or override a filtered AOT plan.
            if (method.IsVoidReturn || (!core && def.Module != _method.Module) || !def.HasBody || def.Body.HasExceptionHandlers ||
                def.Body.HasVariables || def.Body.Instructions.Count > 10 || def.HasGenericParameters ||
                owner.IsInterface || owner.IsExplicitLayout || owner.HasClassLayout ||
                def.CustomAttributes.Any(a => a.TypeFullName == "AotMethodAttribute"))
                return false;
            bool selected = _manifestService.ShouldAOT(method.Method);
            if (!selected)
            {
                bool permitted = constrained && def.Module == _method.Module
                    ? _manifestService.Manifest.AllowsInlineImplementation(def)
                    : core && !_manifestService.Manifest.AssemblyPlans.ContainsKey(def.Module.Assembly.Name) &&
                      _manifestService.Manifest.AllowsImplicitCoreLib(def);
                if (!permitted) return false;
            }

            var il = def.Body.Instructions;
            var stack = _curState.runStackDatas;
            int first = stack.Count - method.ParamCountIncludeThis;
            if (first < 0) return false;
            string name = "leanclr_inline_" + method.UnsharedUniqueName;
            string expression;
            string signature;
            string actuals;
            string limit = null;
            string receiver = null;
            string index = null;

            if (method.IsStatic)
            {
                if (owner.FindStaticConstructor() != null || method.RetType.ElementType != ElementType.I4 ||
                    method.ParamsIncludeThis.Any(p => p.Type.ElementType != ElementType.I4))
                    return false;
                if (il.Count == 2 && il[1].OpCode.Code == Code.Ret && il[0].IsLdcI4() && method.ParamCountIncludeThis == 0)
                {
                    signature = actuals = "";
                    expression = $"(int32_t){il[0].GetLdcI4Value()}";
                }
                else if (il.Count == 4 && il[0].OpCode.Code == Code.Ldarg_0 && il[1].OpCode.Code == Code.Ldarg_1 &&
                         il[2].OpCode.Code is Code.Add or Code.Sub or Code.Mul && il[3].OpCode.Code == Code.Ret &&
                         method.ParamCountIncludeThis == 2)
                {
                    signature = "int32_t a, int32_t b";
                    actuals = $"{GetEvalVariableName(stack[first])}, {GetEvalVariableName(stack[first + 1])}";
                    expression = $"leanclr::utils::IntegerMath::{il[2].OpCode.Name}<int32_t>(a, b)";
                }
                else return false;
            }
            else
            {
                // Only layouts represented by ordinary generated structs are eligible.
                if (owner.IsEnum || owner.IsPrimitive || owner.IsGlobalModuleType || owner.FullName is "System.String" or "System.TypedReference" ||
                    method.DeclaringType.ToTypeSig().ContainsGenericParameter || stack[first].type is not (EvalDataType.Ref or EvalDataType.I))
                    return false;
                bool item = core && !constrained && owner.FullName == "System.Collections.Generic.List`1" &&
                            def.Name == "get_Item" && method.ParamCountIncludeThis == 2 &&
                            method.ParamsIncludeThis[1].Type.ElementType == ElementType.I4 && MatchesCheckedItem(il);
                bool masked = il.Count == 5 && il[2].IsLdcI4() && il[3].OpCode.Code == Code.And &&
                              method.RetType.ElementType == ElementType.I4;
                if (!item && !((il.Count == 3 || masked) && method.ParamCountIncludeThis == 1 &&
                    il[0].OpCode.Code == Code.Ldarg_0 && il[1].OpCode.Code == Code.Ldfld && il[^1].OpCode.Code == Code.Ret))
                    return false;
                if (!IsInlineScalar(method.RetType) && !IsInlineReference(method.RetType)) return false;
                var type = _metadataService.GetTypeDetail(method.DeclaringType);
                var field = InlineField(type, il[item ? 6 : 1]);
                if (field == null) return false;
                if (item)
                {
                    var size = InlineField(type, il[2]);
                    if (size?.Type.ElementType != ElementType.I4 || field.Type is not SZArraySig array ||
                        !TypeEqualityComparer.Instance.Equals(array.Next, method.RetType)) return false;
                    limit = size.Name;
                    index = GetEvalVariableName(stack[first + 1]);
                    expression = $"leanclr::codegen::get_array_element_data_at<{GetExactTypeName(method.RetType)}>(self->{field.Name}, index)";
                }
                else
                {
                    if (!TypeEqualityComparer.Instance.Equals(field.Type, method.RetType)) return false;
                    expression = $"self->{field.Name}" + (masked ? $" & (int32_t){il[2].GetLdcI4Value()}" : "");
                }
                _forwardDeclaration.AddTypeForwardDefine(method.DeclaringType);
                string ptr = GetExactTypeName(method.DeclaringType, true) + (owner.IsValueType ? "*" : "");
                signature = ptr + " self" + (item ? ", int32_t index" : "");
                receiver = GetEvalVariableName(stack[first]);
                actuals = $"({ptr}){receiver}" + (item ? $", {index}" : "");
            }

            var result = CreateEvalVariableFromTypeSig(method.RetType);
            string ret = GetTypeName(result);
            string body = limit == null ? $"static inline {ret} {name}({signature}) noexcept {{ return ({ret})({expression}); }}" :
                $"static inline bool {name}({signature}, {ret}& value) noexcept {{ if ((uint32_t)index >= (uint32_t)self->{limit}) return false; value = ({ret})({expression}); return true; }}";
            if (!_forwardDeclaration.AddInlineBody(name, body)) return false;
            if (core) _globalConfig.InlineCoreLibMvid = def.Module.Mvid;
            var stats = _globalConfig.InstructionOptimizations;
            if (selected) stats.InlineAotCalls++;
            else stats.InlineOnlyCalls++;
            if (constrained) stats.InlineConstrained++;

            // Snapshot the original stack only on edges that can enter the VM.
            if (receiver != null)
                EmitInlineNullGuard(inst, stack[first]);
            string dst = GetEvalVariableName(result);
            if (limit == null)
                _bodyWriter.AddLine($"{ret} {dst} = {name}({actuals});");
            else
            {
                stats.InlineColdPaths++;
                _bodyWriter.AddLine($"{ret} {dst};");
                _bodyWriter.AddLine($"if (!{name}({actuals}, {dst}))");
                _bodyWriter.BeginBlock();
                WriteRootSnapshot(inst);
                EmitCallCommon(inst, method, () => _runtimeResolvedMetadatas.GetMethodVariable(operand, method).GetFullReferenceVariableName(),
                    stack.GetRange(first, method.ParamCountIncludeThis), result);
                _bodyWriter.EndBlock();
            }
            Pop(method.ParamCountIncludeThis);
            PushStack0(stack, result);
            return true;
        }

        private void EmitInlineNullGuard(Instruction inst, EvalVariable receiver)
        {
            _bodyWriter.AddLine($"if ({GetUnlikelyExpr("!" + GetEvalVariableName(receiver))})");
            _bodyWriter.BeginBlock();
            WriteRootSnapshot(inst, receiver);
            EmitThrowRuntimeError(inst, "NullReference");
            _bodyWriter.EndBlock();
        }

        private static bool IsInlineScalar(TypeSig type) => type.ElementType is ElementType.Boolean or ElementType.Char or
            ElementType.I1 or ElementType.U1 or ElementType.I2 or ElementType.U2 or ElementType.I4 or ElementType.U4 or
            ElementType.I8 or ElementType.U8 or ElementType.R4 or ElementType.R8 or ElementType.I or ElementType.U;

        private static bool IsInlineReference(TypeSig type) => type.ElementType is ElementType.Class or ElementType.String or
            ElementType.Object or ElementType.SZArray or ElementType.Array || type is GenericInstSig { IsValueType: false };

        private static FieldDetail InlineField(TypeDetail type, Instruction inst)
        {
            var def = ((IField)inst.Operand).ResolveFieldDef();
            if (def == null || def.DeclaringType != type.TypeDef || def.IsStatic || def.FieldType is ModifierSig) return null;
            return type.InstanceFieldsExcludeParent.FirstOrDefault(f => f.FieldBase == def);
        }

        private static bool MatchesCheckedItem(IList<Instruction> il) =>
            il.Count == 10 && il[0].OpCode.Code == Code.Ldarg_1 && il[1].OpCode.Code == Code.Ldarg_0 &&
            il[2].OpCode.Code == Code.Ldfld && il[3].OpCode.Code is Code.Blt_Un_S or Code.Blt_Un && il[3].Operand == il[5] &&
            il[4].OpCode.Code == Code.Call && il[4].Operand is IMethod { DeclaringType.FullName: "System.ThrowHelper",
                Name.String: "ThrowArgumentOutOfRange_IndexException" or "ThrowArgumentOutOfRange_IndexMustBeLessException" } &&
            il[5].OpCode.Code == Code.Ldarg_0 && il[6].OpCode.Code == Code.Ldfld && il[7].OpCode.Code == Code.Ldarg_1 &&
            il[8].OpCode.Code == Code.Ldelem && il[8].Operand is ITypeDefOrRef element && element.ToTypeSig() is GenericVar { Number: 0 } &&
            il[9].OpCode.Code == Code.Ret;

        private bool TryGetInlineReceiver(MethodDetail declaration, out MethodDetail implementation)
        {
            implementation = null;
            if (!declaration.DeclaringTypeDef.IsInterface || declaration.MethodDef.HasGenericParameters ||
                declaration.MethodDef.HasBody || declaration.IsStatic || _prefixData is not ConstraintedData prefix)
                return false;
            var sig = prefix.ConstrainedType.ToTypeSig();
            if (sig is not GenericInstSig || !sig.IsValueType || sig.ContainsGenericParameter) return false;
            var type = _metadataService.GetTypeDetail(prefix.ConstrainedType);
            if (type.TypeDef.Interfaces.Count != 1 || type.TypeDef.Methods.Any(m => m.HasOverrides) ||
                !TypeEqualityComparer.Instance.Equals(LeanAOT.Core.MetaUtil.Inflate(
                    type.TypeDef.Interfaces[0].Interface.ToTypeSig(), type.GAC), declaration.DeclaringType.ToTypeSig()))
                return false;
            var target = FindVirtualMethodImplOnKlass(type, declaration);
            if (target == null) return false;
            implementation = _metadataService.GetMethodDetail(target);
            return implementation.MethodDef is { IsPublic: true, IsFinal: true } &&
                   TypeEqualityComparer.Instance.Equals(implementation.RetType, declaration.RetType);
        }
    }
}
