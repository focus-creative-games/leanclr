using dnlib.DotNet.Emit;
using LeanAOT.Core;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        private bool _diagnosticScope;
        private bool _splitDiagnostics;

        private bool ShouldSplitDiagnostics()
        {
            // Bound code growth. Do not duplicate calli caches, EH snapshots or
            // methods with long argument lists. Only FULL has per-call sites.
            if (_globalConfig.CompactDiagnostics || ExceptionHandoff || _codeSize > 64 || _method.ParamCountIncludeThis > 4)
                return false;
            var instructions = _method.MethodDef.Body.Instructions;
            bool small = instructions.Count <= 12 && _codeSize <= 32;
            if (!small && _globalConfig.DiagnosticsLevel != 2) return false;
            bool loop = false;
            int calls = 0;
            foreach (var instruction in instructions)
            {
                if (instruction.OpCode.Code is Code.Calli or Code.Tailcall or Code.Switch) return false;
                if (instruction.OpCode.FlowControl == FlowControl.Call && ++calls > 3) return false;
                if (instruction.Operand is Instruction target && target.Offset < instruction.Offset)
                    loop = true;
            }
            return small || (loop && calls != 0);
        }

        private void WriteDiagnosticHeader()
        {
            int level = _globalConfig.DiagnosticsLevel;
            var module = _method.ModuleOfMethodDef;
            string name = level == 0 ? null : $"{module.Assembly?.Name}!{_method.FullName}";
            _diagnosticScope = level != 0 && (string.IsNullOrEmpty(_globalConfig.DiagnosticsFilter) ||
                name.Contains(_globalConfig.DiagnosticsFilter, StringComparison.Ordinal));
            _splitDiagnostics = _diagnosticScope && ShouldSplitDiagnostics();
            if (_splitDiagnostics)
            {
                _globalConfig.DiagnosticSplitBodies++;
                _headWriter.AddLine("template<class DiagnosticScope>");
                _headWriter.AddLine("static inline " + _method.GenerateSignature(_method.UnsharedUniqueName + "_impl"));
            }
            else
            {
                _headWriter.AddLine(_method.GenerateMethodDeclaring());
            }
            _headWriter.AddLine("{");
            if (!_diagnosticScope)
            {
                _globalConfig.DiagnosticOmitted++;
                return;
            }

            // Share one immutable descriptor across specializations. Only the
            // tracing path needs a ticket, even when the body contains loops.
            _globalConfig.DiagnosticBodies++;
            string instance = _method.IsGeneric ? "__aot_method" : "nullptr";
            string descriptor = _method.UnsharedUniqueName + "_diag_body";
            string mvid = string.Join(",", (module.Mvid ?? Guid.Empty).ToByteArray());
            _beforeBodyWriter.AddLine($"static_assert(LEANCLR_DIAG_METHODS && LEANCLR_DIAGNOSTICS >= {level}, \"Enable FULL or BASIC with LEANCLR_BASIC_STACK for matching LeanAOT probes\");");
            _beforeBodyWriter.AddLine($"static constexpr leanclr::diagnostics::Body {descriptor} = {{\"{StringUtil.EscapeCppString(name)}\", 0x{_method.MethodDef.MDToken.Raw:X8}u, {level}u, {_globalConfig.DiagnosticBodies}u, {{{mvid}}}}};");
            string scope = _splitDiagnostics ? "DiagnosticScope" : "leanclr::diagnostics::AotScope";
            _headWriter.AddLine($"    {scope} ___diag({descriptor}, {instance});");
        }

        private void WriteDiagnosticDispatch()
        {
            // Keep the registered entry and ABI unchanged. Select once per
            // invocation, never cache a session flag across child invocations.
            string name = _method.UnsharedUniqueName;
            string args = _method.WithMethodContext(string.Join(", ", _method.ParamsIncludeThis.Select(p => p.Name)), "__aot_method");
            if (_method.UsesStatusOut)
                args = args.Length == 0 ? "__aot_ret" : args + ", __aot_ret";
            _tailWriter.AddLine("static LEANCLR_CODEGEN_NOINLINE " + _method.GenerateSignature(name + "_traced"));
            _tailWriter.AddLine("{");
            _tailWriter.AddLine($"    return {name}_impl<leanclr::diagnostics::AotScope>({args});");
            _tailWriter.AddLine("}");
            _tailWriter.AddLine(_method.GenerateMethodDeclaring());
            _tailWriter.AddLine("{");
            _tailWriter.AddLine($"    if (!leanclr::diagnostics::active) return {name}_impl<leanclr::codegen::InactiveAotScope>({args});");
            _tailWriter.AddLine($"    return {name}_traced({args});");
            _tailWriter.AddLine("}");
        }
    }
}
