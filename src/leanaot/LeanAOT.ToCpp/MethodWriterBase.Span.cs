using dnlib.DotNet;
using dnlib.DotNet.Emit;
using System.Collections.Generic;
using System.Linq;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        // Mono wraps the byref in ByReference<T>. CoreLib stores T& directly.
        // Never infer a span ABI from a user-defined type's name alone.
        private bool IsRuntimeSpan(TypeDef type)
        {
            if (type.Namespace != "System" || !type.IsValueType || type.HasClassLayout || !type.IsSequentialLayout ||
                type.Module != _corlibTypes.Object.TypeDefOrRef.ResolveTypeDef()?.Module ||
                type.Fields.Count != 2 || type.Fields.Any(f => f.IsStatic) ||
                type.Fields[1].FieldType.ElementType != ElementType.I4)
                return false;

            var first = type.Fields[0].FieldType;
            if (type.Module.Name == "System.Private.CoreLib.dll")
                return first is ByRefSig byRef && byRef.Next is GenericVar { Number: 0 };
            if (type.Module.Name != "mscorlib.dll" || first is not GenericInstSig wrapper ||
                wrapper.GenericArguments.Count != 1 || wrapper.GenericArguments[0] is not GenericVar { Number: 0 })
                return false;

            var def = wrapper.GenericType.TypeDefOrRef.ResolveTypeDef();
            return def?.Module == type.Module && def.FullName == "System.ByReference`1" && def.IsValueType &&
                !def.HasClassLayout && def.IsSequentialLayout && def.Fields.Count == 1 && !def.Fields[0].IsStatic &&
                def.Fields[0].FieldType.ElementType == ElementType.I;
        }

        private bool TryGetSpanStride(TypeSig element, out string stride)
        {
            stride = null;
            if (element.ContainsGenericParameter || element.ElementType is ElementType.Void or ElementType.TypedByRef
                or ElementType.Ptr or ElementType.FnPtr or ElementType.ByRef)
                return false;
            if (!element.IsValueType)
            {
                stride = "sizeof(void*)";
                return true;
            }
            if (element is not CorLibTypeSig)
            {
                // Restrict sizeof to layouts whose field alignment is known on the target.
                // Nested structs, explicit offsets, custom packing and sizes keep the runtime stride.
                var detail = _metadataService.GetTypeDetail(element.ToTypeDefOrRef());
                var def = detail.TypeDef;
                if (!def.IsEnum && (!def.IsSequentialLayout || def.HasClassLayout || detail.InstanceFieldsExcludeParent.Count == 0 ||
                    detail.InstanceFieldsExcludeParent.Any(f => f.Type is not CorLibTypeSig)))
                    return false;
                _forwardDeclaration.AddTypeForwardDefine(element);
            }
            stride = $"sizeof({GetExactTypeName(element, true)})";
            return true;
        }

        private bool TryEmitSpanCall(Instruction inst, MethodDetail method, List<EvalVariable> args, EvalVariable result)
        {
            var def = method.MethodDef;
            if (method.IsStatic || def.IsConstructor || def.HasGenericParameters || !IsRuntimeSpan(def.DeclaringType) ||
                method.DeclaringType.ToTypeSig() is not GenericInstSig span || span.GenericArguments.Count != 1)
                return false;

            var name = def.Name.String;
            var sig = def.MethodSig;
            var count = sig.Params.Count;
            var ret = sig.RetType.RemovePinnedAndModifiers();
            bool supported = name switch
            {
                "get_Length" => count == 0 && ret.ElementType == ElementType.I4,
                "get_IsEmpty" => count == 0 && ret.ElementType == ElementType.Boolean,
                "get_Item" => count == 1 && ret is ByRefSig item && item.Next is GenericVar { Number: 0 },
                "Slice" => count is 1 or 2 && ret is GenericInstSig slice &&
                    slice.GenericType.TypeDefOrRef.ResolveTypeDef() == def.DeclaringType &&
                    slice.GenericArguments.Count == 1 && slice.GenericArguments[0] is GenericVar { Number: 0 },
                _ => false
            };
            if (!supported || sig.Params.Any(p => p.ElementType != ElementType.I4) ||
                !TryGetSpanStride(span.GenericArguments[0], out string stride))
                return false;

            // The receiver may be null even if optional null checks are disabled. A default span,
            // however, has a valid receiver and a null data pointer. Only check the former.
            var receiver = GetEvalVariableName(args[0]);
            var dst = GetEvalVariableName(result);
            _bodyWriter.BeginBlock();
            _bodyWriter.AddLine($"{VmFunctionNames.GOTO_CHECK_NULL_REFERENCE}({receiver}, {CurrentMethodReference}, {GetCurrentIpOffset(inst)});");
            _bodyWriter.AddLine("leanclr::vm::RtReadOnlySpan<uint8_t> ___span;");
            _bodyWriter.AddLine($"std::memcpy(&___span, (const void*){receiver}, sizeof(___span));");
            if (count == 0)
            {
                _bodyWriter.AddLine($"{dst} = ___span.length{(name == "get_IsEmpty" ? " == 0" : "")};");
            }
            else
            {
                bool index = name == "get_Item";
                var start = GetEvalVariableExprWithCast(args[1], "int32_t");
                var length = count == 2 ? GetEvalVariableExprWithCast(args[2], "int32_t") : null;
                string invalid = $"(uint32_t){start} {(index ? ">=" : ">")} (uint32_t)___span.length";
                // Subtraction after validating start avoids signed addition overflow on wasm32.
                if (length != null)
                    invalid += $" || (uint32_t){length} > (uint32_t)___span.length - (uint32_t){start}";
                _bodyWriter.AddLine($"if ({GetUnlikelyExpr(invalid)})");
                _bodyWriter.BeginBlock();
                EmitThrowRuntimeError(inst, index ? "IndexOutOfRange" : "ArgumentOutOfRange");
                _bodyWriter.EndBlock();
                // Byte addressing supports unaligned buffers. Integer addition also handles default.Slice(0).
                string address = $"(uintptr_t)___span.pointer + (uintptr_t){start} * {stride}";
                if (index)
                    _bodyWriter.AddLine($"{dst} = (intptr_t)({address});");
                else
                {
                    _bodyWriter.AddLine($"static_assert(sizeof({dst}) == sizeof(___span));");
                    _bodyWriter.AddLine($"___span.pointer = (const uint8_t*)({address});");
                    _bodyWriter.AddLine($"___span.length = {length ?? $"___span.length - {start}"};");
                    _bodyWriter.AddLine($"std::memcpy(&{dst}, &___span, sizeof(___span));");
                }
            }
            _bodyWriter.EndBlock();
            return true;
        }
    }
}
