using dnlib.DotNet;
using dnlib.DotNet.Emit;

namespace LeanAOT.ToCpp
{
    public sealed class InstructionOptimizationStats
    {
        public int InlineDefinitions { get; internal set; }
        public int InlineAotCalls { get; internal set; }
        public int InlineOnlyCalls { get; internal set; }
        public int InlineColdPaths { get; internal set; }
        public int InlineIntrinsics { get; internal set; }
        public int InlineConstrained { get; internal set; }
        public int InlineBudgetRejected { get; internal set; }
        public int BoxNullCandidates { get; internal set; }
        public int BoxNullFolded { get; internal set; }
        public int BoxNullDisabled { get; internal set; }
        public int BoxNullReference { get; internal set; }
        public int BoxNullUncertainOrNullable { get; internal set; }
        public int TypeOfCandidates { get; internal set; }
        public int TypeOfFused { get; internal set; }
        public int TypeOfDisabled { get; internal set; }
        public int TypeOfUnsupported { get; internal set; }
    }

    partial class MethodWriterBase
    {
        // Only inspect instructions in this block. A branch target or EH boundary
        // inside a pattern must still see its original input stack.
        private bool TryFoldBoxNull(BasicBlock block, ref int index, ITypeDefOrRef type)
        {
            var il = block.instructions;
            if (_curPrefixs != PrefixFlags.None || index + 1 >= il.Count)
                return false;
            var next = il[index + 1].OpCode.Code;
            bool direct = next is Code.Brtrue or Code.Brtrue_S or Code.Brfalse or Code.Brfalse_S;
            if (!direct && (next != Code.Ldnull || index + 2 >= il.Count))
                return false;
            var last = il[index + (direct ? 1 : 2)];
            var code = last.OpCode.Code;
            if (!direct && code is not (Code.Ceq or Code.Cgt_Un or Code.Beq or Code.Beq_S or Code.Bne_Un or Code.Bne_Un_S))
                return false;

            var stats = _globalConfig.InstructionOptimizations;
            stats.BoxNullCandidates++;
            if (_globalConfig.DisableBoxNullFolding)
            {
                stats.BoxNullDisabled++;
                return false;
            }
            var sig = type.ToTypeSig().RemovePinnedAndModifiers();
            if (sig.ContainsGenericParameter || MayBoxToNullReference(sig) ||
                sig.ElementType is ElementType.ByRef or ElementType.Ptr or ElementType.FnPtr or ElementType.TypedByRef or ElementType.Void ||
                (sig is GenericInstSig generic && generic.GenericType.TypeDefOrRef.ResolveTypeDef() == null))
            {
                stats.BoxNullUncertainOrNullable++;
                return false;
            }
            if (!sig.IsValueType)
            {
                stats.BoxNullReference++; // EmitBox already lowers this to a reference conversion.
                return false;
            }

            // The producer has already executed, including side effects and throws.
            // Keep the standard branch emitter for stack transfers along both edges.
            stats.BoxNullFolded++;
            Pop();
            bool nonEqual = code is Code.Cgt_Un or Code.Bne_Un or Code.Bne_Un_S;
            EmitLoadInt32(il[index], direct || nonEqual ? 1 : 0);
            if (!direct)
            {
                index += 2;
                if (code is not (Code.Ceq or Code.Cgt_Un))
                    EmitBranchTrueOrFalse(last, (Instruction)last.Operand, true);
            }
            return true;
        }

        private bool TryFuseTypeOf(BasicBlock block, ref int index, object token)
        {
            if (_curPrefixs != PrefixFlags.None || token is not ITypeDefOrRef type || index + 1 >= block.instructions.Count)
                return false;
            var call = block.instructions[index + 1];
            if (call.OpCode.Code != Code.Call || call.Operand is not IMethod target || target.Name != "GetTypeFromHandle")
                return false;
            var stats = _globalConfig.InstructionOptimizations;
            stats.TypeOfCandidates++;
            if (_globalConfig.DisableTypeOfFusion)
            {
                stats.TypeOfDisabled++;
                return false;
            }
            var method = _method.InflateMethod(target);
            var detail = _metadataService.GetMethodDetail(method);
            var def = detail.MethodDef;
            var sig = type.ToTypeSig();
            if (!detail.IsStatic || def.HasGenericParameters || method is MethodSpec ||
                def.FullName != "System.Type System.Type::GetTypeFromHandle(System.RuntimeTypeHandle)" ||
                def.Module != _corlibTypes.Object.TypeDefOrRef.ResolveTypeDef()?.Module ||
                (def.Module.Name != "mscorlib.dll" && def.Module.Name != "System.Private.CoreLib.dll") ||
                sig.ContainsGenericParameter || sig.ElementType is ElementType.ByRef or ElementType.Ptr or ElementType.FnPtr ||
                (type is not TypeSpec && type.ResolveTypeDef()?.HasGenericParameters != false))
            {
                stats.TypeOfUnsupported++;
                return false;
            }

            // For a supported type token the canonical reflection
            // lookup accepts klass directly. Keep call-site roots and exception IP.
            stats.TypeOfFused++;
            var klass = _runtimeResolvedMetadatas.GetTypeVariable(type, null);
            _forwardDeclaration.AddMethodForwardDeclaration(method);
            if (ExceptionHandoff) _bodyWriter.AddLine($"___eh_ip = {call.Offset};");
            WriteRootSnapshot(call);
            EmitRunClassStaticConstructor(call, detail, method);
            var result = PushStack(detail.RetType);
            EmitDeclaringAssignOrThrow(call, result,
                $"leanclr::vm::Reflection::get_klass_reflection_object({klass.GetFullReferenceVariableName()})");
            ++index;
            return true;
        }
    }
}
