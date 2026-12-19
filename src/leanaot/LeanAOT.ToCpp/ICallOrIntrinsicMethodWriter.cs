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
            if (_method.IsVoidReturn)
            {
                _bodyWriter.AddLine($"return leanclr::codegen::invoke_native(&{funcFullName}{(argsStr.Length == 0 ? "" : ", " + argsStr)});");
            }
            else
            {
                string relaxRetTypeName = MethodGenerationUtil.GetCppTypeNameAsFieldOrArgOrLoc(_method.RetType, TypeNameRelaxLevel.AbiRelaxed);
                _bodyWriter.AddLine($"using __RetType = leanclr::core::function_return<decltype({funcFullName})>::type;");
                _bodyWriter.AddLine($"return leanclr::codegen::invoke_native(&{funcFullName}{(argsStr.Length == 0 ? "" : ", " + argsStr)}).cast<{relaxRetTypeName}>();");
            }
        }
    }
}
