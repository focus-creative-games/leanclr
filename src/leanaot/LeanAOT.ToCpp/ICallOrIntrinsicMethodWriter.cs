using System.Text;

namespace LeanAOT.ToCpp
{

    class ICallOrIntrinsicMethodWriter : SpecialMethodWriterBase
    {

        public ICallOrIntrinsicMethodWriter(MethodDetail method, IMethodBodyCodeFilePart methodBodyCodeFile, RuntimeApiEntry entry) : base(method, methodBodyCodeFile, entry)
        {

        }

        protected override void WriteMethodBody()
        {
            var argsStr = MethodGenerationUtil.CreateMethodFunctionArgsWithoutCast(_method);
            string namespaceStr = _entry.MethodKind == MethodKind.ICall || _entry.MethodKind == MethodKind.ICallNewObj ? "leanclr::icalls" : "leanclr::intrinsics";
            string funcFullName = $"{namespaceStr}::{_entry.Func}";
            string nativeArgs = argsStr.Length == 0 ? "" : ", " + argsStr;
            string call = $"leanclr::codegen::invoke_runtime_api(&{funcFullName}{nativeArgs})";
            if (_method.IsVoidReturn)
                _bodyWriter.AddLine($"return {call};");
            else
                _bodyWriter.AddLine($"return {call}.cast<{MethodGenerationUtil.GetAbiRelaxedTypeName(_method.RetType)}>();");
        }
    }
}
