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
            string funcFullName = _entry.GetFunctionName(_method);
            string nativeArgs = argsStr.Length == 0 ? "" : ", " + argsStr;
            string call = $"leanclr::codegen::invoke_runtime_api(&{funcFullName}{nativeArgs})";
            if (_method.IsVoidReturn)
                _bodyWriter.AddLine($"return {call};");
            else
                _bodyWriter.AddLine($"return leanclr::codegen::adapt_runtime_result<{MethodGenerationUtil.GetAbiRelaxedTypeName(_method.RetType)}>({call});");
        }
    }
}
