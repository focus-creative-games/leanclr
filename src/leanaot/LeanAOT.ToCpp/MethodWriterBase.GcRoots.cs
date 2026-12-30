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

        private bool? _parallelHeapWriter;
        private bool _heapLoopClassified;
        private bool _heapGraph;

        private bool? ParallelHeapWriter
        {
            get
            {
                if (!_heapLoopClassified)
                {
                    _parallelHeapWriter = ClassifyHeapLoop();
                    _heapLoopClassified = true;
                }
                return _parallelHeapWriter;
            }
        }

        private bool? ClassifyHeapLoop()
        {
            var m = _method.MethodDef;
            static bool Receiver(TypeSig t) => t.ElementType == ElementType.Class ||
                t is SZArraySig arr && arr.Next.ElementType is ElementType.I4 or ElementType.Class;
            static bool AllowedType(TypeSig t) => t.ElementType == ElementType.I4 || Receiver(t);
            if (!IsNet10Profile || !m.IsStatic || _method.IsGeneric || _globalConfig.EnableProfileInstrumentation || m.Body.HasExceptionHandlers ||
                m.ReturnType.ElementType is not (ElementType.I4 or ElementType.Void) || m.Parameters.Count > 8 ||
                !m.Parameters.Any(p => Receiver(p.Type)) || !m.Parameters.All(p => AllowedType(p.Type)) ||
                !m.Body.Variables.All(v => AllowedType(v.Type))) return null;
            if (!m.Body.Instructions.Any(i => i.Operand is Instruction t && t.Offset <= i.Offset)) return null;
            bool writer = false, graph = false;
            foreach (var inst in m.Body.Instructions)
            {
                int b = (ushort)inst.OpCode.Value;
                if (b is 0x7b or 0x7d)
                {
                    var field = _metadataService.GetFieldDetail((IField)inst.Operand).FieldBase;
                    if (field.IsStatic || field.DeclaringType.IsValueType) return null;
                    if (field.FieldType.ElementType != ElementType.I4)
                    {
                        if (b == 0x7d || field.FieldType.ElementType is not (ElementType.Class or ElementType.SZArray)) return null;
                        graph = true;
                    }
                    writer |= b == 0x7d;
                }
                else if (b == 0x9a) graph = true;
                else if (b == 0x9e) writer = true; // stelem.i4
                else if (!(b == 0 || (b >= 2 && b <= 0x0e) || b == 0x11 || b == 0x13 || (b >= 0x14 && b <= 0x20) ||
                           b == 0x25 || b == 0x26 || b == 0x2a || (b >= 0x2b && b <= 0x44) || (b >= 0x58 && b <= 0x5a) ||
                           (b >= 0x5f && b <= 0x66) || b == 0x69 || b == 0x8e || b == 0x94 || (b >= 0xfe01 && b <= 0xfe05))) return null;
            }
            _heapGraph = graph;
            return writer;
        }

        private void TouchHeapReceiver(EvalVariable obj)
        {
            if (!ParallelHeapWriter.HasValue || !_heapGraph) return;
            _bodyWriter.AddLine("#if defined(LEANCLR_EXECUTION_FULL)");
            _bodyWriter.AddLine($"leanclr::vm::execution.touch_receiver((const void*){GetEvalVariableName(obj)});");
            _bodyWriter.AddLine("#endif");
        }

        private void WriteRootSnapshot(Instruction instruction, EvalVariable knownNull = null)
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
                _bodyWriter.AddLine("if (leanclr::vm::Thread::stopping_worker()) return leanclr::RtErr::RuntimeShutdown;");
            }
            else
                _rootSnapshotSeen = true;
            var roots = new List<(string Name, string Type)>();
            roots.AddRange(_curState.runStackDatas.Where(v => v != knownNull && v.type is EvalDataType.Ref or EvalDataType.I or EvalDataType.ValueType)
                .Select(v => (GetEvalVariableName(v), GetTypeName(v))));
            roots = roots.DistinctBy(r => r.Name).ToList();
            if (roots.Count != 0)
                (loop ? _loopCapacityExpressions : _rootCapacityExpressions).Add(string.Join(" + ", roots.Select(r => $"((sizeof({r.Type}) + sizeof(uintptr_t) - 1) / sizeof(uintptr_t))")));
            _bodyWriter.AddLine($"___aot_roots.assign({{{string.Join(", ", roots.Select(r => $"leanclr::codegen::AotRootRange::from({r.Name})"))}}});");
            if (loop)
            {
                _bodyWriter.AddLine(ParallelHeapWriter.HasValue ? "___heap_scope.poll();" : "leanclr::vm::NativeWaitScope yield;");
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
                if (_parallelHeapWriter is bool writer)
                {
                    var receivers = _parameterVariables.Where(p => p.Type.ElementType is ElementType.SZArray or ElementType.Class).Select(GetParameterName).ToList();
                    _localsWriter.AddLine($"const void* ___receivers[] = {{{string.Join(", ", receivers)}}};");
                    _localsWriter.AddLine($"leanclr::vm::ParallelHeapScope ___heap_scope(___receivers, {receivers.Count}, {(writer ? "true" : "false")}, {(_heapGraph ? "true" : "false")});");
                }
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
