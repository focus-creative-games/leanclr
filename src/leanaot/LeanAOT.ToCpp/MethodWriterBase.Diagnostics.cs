using LeanAOT.Core;

namespace LeanAOT.ToCpp
{
    partial class MethodWriterBase
    {
        private bool _diagnosticScope;

        private void WriteDiagnosticScope()
        {
            int level = _globalConfig.DiagnosticsLevel;
            if (level == 0)
            {
                _globalConfig.DiagnosticOmitted++;
                return;
            }
            var module = _method.ModuleOfMethodDef;
            string name = $"{module.Assembly?.Name}!{_method.FullName}";
            if (!string.IsNullOrEmpty(_globalConfig.DiagnosticsFilter) &&
                !name.Contains(_globalConfig.DiagnosticsFilter, StringComparison.Ordinal))
            {
                _globalConfig.DiagnosticOmitted++;
                return;
            }

            // Keep ordinary methods free of a runtime metadata resolution solely
            // for diagnostics. Shared generic bodies need the actual instance.
            _diagnosticScope = true;
            _globalConfig.DiagnosticBodies++;
            string instance = _method.IsGeneric ? "__aot_method" : "nullptr";
            _headWriter.AddLine($"    static_assert(LEANCLR_DIAG_METHODS && LEANCLR_DIAGNOSTICS >= {level}, \"Enable FULL or BASIC with LEANCLR_BASIC_STACK for matching LeanAOT probes\");");
            string mvid = string.Join(",", (module.Mvid ?? Guid.Empty).ToByteArray());
            _headWriter.AddLine($"    static constexpr leanclr::diagnostics::Body ___body = {{\"{StringUtil.EscapeCppString(name)}\", 0x{_method.MethodDef.MDToken.Raw:X8}u, {level}u, {_globalConfig.DiagnosticBodies}u, {{{mvid}}}}};");
            _headWriter.AddLine($"    leanclr::diagnostics::AotScope ___diag(___body, {instance});");
        }
    }
}
