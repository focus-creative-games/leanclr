using dnlib.DotNet;
using dnlib.DotNet.Emit;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        private readonly HashSet<string> _rootCapacityExpressions = new(StringComparer.Ordinal);
        private bool _rootSnapshotSeen;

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

        private bool? _isolatedLoop;
        private bool _heapLoop, _heapWriter, _heapGraph, _heapDeferred;
        private bool IsIsolatedLoop()
        {
            var m = _method.MethodDef;
            if (_globalConfig.EnableProfileInstrumentation || (!m.IsStatic && m.DeclaringType.IsValueType) || m.Body.HasExceptionHandlers ||
                m.ReturnType.ElementType is not (ElementType.I4 or ElementType.I8 or ElementType.R4 or ElementType.R8 or ElementType.Void) ||
                m.Parameters.Any(p => p.Type.ElementType is not (ElementType.I4 or ElementType.I8 or ElementType.R4 or ElementType.R8 or ElementType.Class or ElementType.SZArray)) ||
                m.Body.Variables.Any(v => v.Type.ElementType is not (ElementType.I4 or ElementType.I8 or ElementType.R4 or ElementType.R8 or ElementType.Class or ElementType.SZArray))) return false;
            bool heap = m.Parameters.Any(p => NeedsRootType(p.Type));
            if (!heap && m.ReturnType.ElementType != ElementType.I4) return false;
            if (heap && (_method.IsGeneric || m.Parameters.Count > 8)) return false;
            bool loop = false, branch = false;
            uint prefix = 0;
            foreach (var inst in m.Body.Instructions)
            {
                int b = (ushort)inst.OpCode.Value;
                if (b >= 0x2b && b <= 0x44)
                {
                    branch = true;
                    if (inst.Operand is not Instruction target || target.Offset < prefix) return false;
                    loop |= target.Offset <= inst.Offset;
                }
                else if (!branch && b is 0x73 or 0x8d)
                {
                    if (_method.IsGeneric || (!heap && !m.Body.Variables.Any(v => NeedsRootType(v.Type)))) return false;
                    _heapDeferred = _heapGraph = heap = true;
                    prefix = inst.Offset + (uint)inst.GetSize();
                }
                else if (heap && b is 0x7b or 0x7d)
                {
                    var field = _metadataService.GetFieldDetail((IField)inst.Operand).FieldBase;
                    if (field.IsStatic || field.FieldType.ElementType is not (ElementType.I4 or ElementType.I8 or ElementType.R4 or ElementType.R8 or ElementType.Class or ElementType.SZArray)) return false;
                    _heapGraph |= NeedsRootType(field.FieldType);
                    _heapWriter |= b == 0x7d;
                }
                else if (heap && b == 0x9a) _heapGraph = true;
                else if (heap && b is 0x14 or 0x94 or 0x96 or 0x98 or 0x99 or (>= 0x9e and <= 0xa1) or 0x8e or (>= 0x69 and <= 0x6c) or (>= 0x21 and <= 0x23))
                    _heapWriter |= b is >= 0x9e and <= 0xa1;
                else if (!(b == 0 || (b >= 2 && b <= 0x0e) || b == 0x11 || b == 0x13 ||
                    (b >= 0x15 && b <= 0x20) || b == 0x25 || b == 0x26 || b == 0x2a ||
                    (b >= 0x58 && b <= 0x5a) || (b >= 0x5f && b <= 0x66) ||
                    (b >= 0xfe01 && b <= 0xfe05))) return false;
            }
            _heapLoop = loop && heap;
            return loop && !heap;
        }

        private void WriteRootSnapshot(Instruction instruction, EvalVariable knownNull = null)
        {
            if (_isolatedLoop ??= IsIsolatedLoop()) return;
            switch (instruction.OpCode.Code)
            {
                case Code.Call: case Code.Callvirt: case Code.Calli: case Code.Newobj:
                case Code.Newarr: case Code.Box: case Code.Ldstr:
                case Code.Ldsfld: case Code.Ldsflda: case Code.Stsfld:
                    break;
                default:
                    if (!(instruction.Operand is Instruction target && target.Offset <= instruction.Offset) &&
                        !(instruction.Operand is IList<Instruction> targets && targets.Any(t => t.Offset <= instruction.Offset))) return;
                    break;
            }
            _rootSnapshotSeen = true;
            var roots = new List<(string Name, string Type)>();
            roots.AddRange(_curState.runStackDatas.Where(v => v != knownNull && v.type is EvalDataType.Ref or EvalDataType.I or EvalDataType.ValueType)
                .Select(v => (GetEvalVariableName(v), GetTypeName(v))));
            roots = roots.DistinctBy(r => r.Name).ToList();
            if (roots.Count != 0)
                _rootCapacityExpressions.Add(string.Join(" + ", roots.Select(r => $"((sizeof({r.Type}) + sizeof(uintptr_t) - 1) / sizeof(uintptr_t))")));
            _bodyWriter.AddLine($"___aot_roots.assign({{{string.Join(", ", roots.Select(r => $"leanclr::codegen::AotRootRange::from({r.Name})"))}}});");
            if (_heapLoop && _heapDeferred && instruction.Operand is Instruction back && back.Offset <= instruction.Offset)
                _bodyWriter.AddLine("___claim.begin();");
            _bodyWriter.AddLine("leanclr::vm::poll();");
        }

        private void WriteRootScope()
        {
            if (_isolatedLoop == true)
                _localsWriter.AddLine("leanclr::vm::NativeScope ___isolated;");
            if (!_rootSnapshotSeen) return;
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
            if (_rootCapacityExpressions.Count == 0 && ranges.Count == 0)
            {
                _localsWriter.AddLine("leanclr::codegen::AotRootScopeNoop ___aot_roots;");
                return;
            }
            string capacity = _rootCapacityExpressions.Count == 0 ? "1" : "std::max({size_t(1), " + string.Join(", ", _rootCapacityExpressions.OrderBy(s => s, StringComparer.Ordinal)) + "})";
            _localsWriter.AddLine($"uintptr_t ___aot_root_buffer[{capacity}];");
            if (ranges.Count != 0)
                _localsWriter.AddLine($"const leanclr::codegen::AotRootRange ___aot_stable_roots[] = {{{string.Join(", ", ranges)}}};");
            _localsWriter.AddLine($"leanclr::codegen::AotRootScope ___aot_roots(___aot_root_buffer, sizeof(___aot_root_buffer) / sizeof(uintptr_t), {(ranges.Count == 0 ? "nullptr" : "___aot_stable_roots")}, {ranges.Count});");
            if (_heapLoop)
            {
                if (_heapDeferred)
                {
                    _localsWriter.AddLine($"leanclr::vm::HeapScope ___claim(nullptr, 0, {(_heapWriter ? "true" : "false")}, true, true);");
                    return;
                }
                var receivers = _parameterVariables.Where(p => NeedsRootType(p.Type)).Select(GetParameterName).ToList();
                _localsWriter.AddLine($"const void* ___receivers[] = {{{string.Join(", ", receivers)}}};");
                _localsWriter.AddLine($"leanclr::vm::HeapScope ___claim(___receivers, {receivers.Count}, {(_heapWriter ? "true" : "false")}, {(_heapGraph ? "true" : "false")});");
            }
        }
    }
}
