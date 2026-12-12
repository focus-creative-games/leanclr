using dnlib.DotNet;
using dnlib.DotNet.Emit;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        private bool IsNet10Profile => GlobalServices.Inst.RuntimeApiCatalog?.ProfileName == "coreclr-net10";
        private bool HasRuntimeGcRoots => IsNet10Profile || GlobalServices.Inst.RuntimeApiCatalog?.ProfileName == "mono-4.5";
        private readonly HashSet<string> _rootCapacityExpressions = new(StringComparer.Ordinal);
        private bool _rootSnapshotSeen;
        private bool _loopSnapshotSeen;
        private readonly HashSet<string> _loopCapacityExpressions = new(StringComparer.Ordinal);

        private static bool NeedsRootType(TypeSig type)
        {
            return type.RemovePinnedAndModifiers().ElementType switch
            {
                ElementType.Class or ElementType.Object or ElementType.String or ElementType.Array or ElementType.SZArray or
                ElementType.ByRef or ElementType.Ptr or ElementType.I or ElementType.U or ElementType.TypedByRef or
                ElementType.ValueType or ElementType.GenericInst => true,
                _ => false,
            };
        }

        private void WriteRootSnapshot(Instruction instruction)
        {
            if (!HasRuntimeGcRoots) return;
            bool loop = false;
            switch (instruction.OpCode.Code)
            {
                case Code.Call: case Code.Callvirt: case Code.Calli: case Code.Newobj:
                case Code.Ldsfld: case Code.Ldsflda: case Code.Stsfld:
                    break;
                default:
                    if (!IsNet10Profile) return;
                    loop = instruction.Operand is Instruction target && target.Offset <= instruction.Offset ||
                           instruction.Operand is IList<Instruction> targets && targets.Any(t => t.Offset <= instruction.Offset);
                    if (!loop) return;
                    break;
            }
            if (loop)
            {
                _loopSnapshotSeen = true;
                _bodyWriter.AddLine("#if defined(LEANCLR_EXECUTION_FULL)");
                _bodyWriter.AddLine("if (leanclr::vm::execution.requested()) {");
            }
            else
                _rootSnapshotSeen = true;
            var roots = new List<(string Name, string Type)>();
            roots.AddRange(_curState.runStackDatas.Where(v => v.type is EvalDataType.Ref or EvalDataType.I or EvalDataType.ValueType)
                .Select(v => (GetEvalVariableName(v), GetTypeName(v))));
            roots = roots.DistinctBy(r => r.Name).ToList();
            if (roots.Count != 0)
                (loop ? _loopCapacityExpressions : _rootCapacityExpressions).Add(string.Join(" + ", roots.Select(r => $"((sizeof({r.Type}) + sizeof(uintptr_t) - 1) / sizeof(uintptr_t))")));
            _bodyWriter.AddLine($"___aot_roots.assign({{{string.Join(", ", roots.Select(r => $"leanclr::codegen::AotRootRange::from({r.Name})"))}}});");
            if (loop)
            {
                _bodyWriter.AddLine("leanclr::vm::NativeWaitScope yield;");
                _bodyWriter.AddLine("}");
                _bodyWriter.AddLine("#endif");
            }
        }

        private void WriteRootScope()
        {
            if (_loopSnapshotSeen)
            {
                _localsWriter.AddLine("#if defined(LEANCLR_EXECUTION_FULL)");
                WriteRootScope(_rootCapacityExpressions.Union(_loopCapacityExpressions).ToArray());
                _localsWriter.AddLine("#else");
            }
            if (_rootSnapshotSeen)
                WriteRootScope(_rootCapacityExpressions);
            if (_loopSnapshotSeen)
                _localsWriter.AddLine("#endif");
        }

        private void WriteRootScope(IReadOnlyCollection<string> capacities)
        {
            var stable = _parameterVariables.Where(p => NeedsRootType(p.Type)).Select(p => (Name: GetParameterName(p), p.Type))
                .Concat(_localVariables.Where(l => NeedsRootType(l.Type)).Select(l => (Name: GetLocalName(l), l.Type))).ToList();
            var ranges = new List<string>();
            foreach (var root in stable)
            {
                ranges.Add($"leanclr::codegen::AotRootRange::from({root.Name})");
                var type = root.Type.RemovePinnedAndModifiers();
                if (type is ByRefSig byref && NeedsRootType(byref.Next))
                {
                    _forwardDeclaration.AddTypeForwardDefine(byref.Next);
                    ranges.Add($"leanclr::codegen::AotRootRange::target<{GetExactTypeName(byref.Next)}>(&{root.Name})");
                }
            }
            if (capacities.Count == 0 && ranges.Count == 0)
            {
                _localsWriter.AddLine("leanclr::codegen::AotRootScopeNoop ___aot_roots;");
                return;
            }
            string capacity = capacities.Count == 0 ? "1" : "std::max({size_t(1), " + string.Join(", ", capacities.OrderBy(s => s, StringComparer.Ordinal)) + "})";
            _localsWriter.AddLine($"uintptr_t ___aot_root_buffer[{capacity}];");
            if (ranges.Count != 0)
                _localsWriter.AddLine($"const leanclr::codegen::AotRootRange ___aot_stable_roots[] = {{{string.Join(", ", ranges)}}};");
            _localsWriter.AddLine($"leanclr::codegen::AotRootScope ___aot_roots(___aot_root_buffer, sizeof(___aot_root_buffer) / sizeof(uintptr_t), {(ranges.Count == 0 ? "nullptr" : "___aot_stable_roots")}, {ranges.Count});");
        }
    }
}
