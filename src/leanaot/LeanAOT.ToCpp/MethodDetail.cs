using dnlib.DotNet;
using LeanAOT.Core;
using System.Text;

namespace LeanAOT.ToCpp
{

    public class ParamDetail
    {
        private readonly ParamDef _paramDef;
        private readonly TypeSig _type;
        private readonly int _index;
        private readonly bool _isThis;
        private readonly string _name;

        public ParamDef ParamDef => _paramDef;
        public TypeSig Type => _type;
        public int Index => _index;
        public bool IsThis => _isThis;
        public string Name => _name;

        public ParamDetail(ParamDef paramDef, TypeSig type, int index, bool isThis, string name)
        {
            _paramDef = paramDef;
            _type = type;
            _index = index;
            _isThis = isThis;
            _name = name;
        }
    }

    public class MethodDetail
    {
        private readonly IMethod _method;
        private readonly MethodDef _methodDef;
        private readonly string _uniqueName;
        private readonly GenericArgumentContext _gac;
        private readonly bool _isGeneric;
        private readonly TypeSig _retType;
        private readonly ParamDetail[] _paramsIncludeThis;

        private readonly ParamDetail _retTypeParam;
        private readonly ITypeDefOrRef _declaringType;

        public MethodDetail(IMethod method)
        {
            _method = method;
            _methodDef = method.ResolveMethodDef();
            _gac = MetaUtil.GetMethodGenericArgumentContext(method);
            _isGeneric = _methodDef != null && (_methodDef.GenericParameters.Count > 0 || _methodDef.DeclaringType.GenericParameters.Count > 0);

            MethodSig methodSig = method.MethodSig;
            _retType = InflateType(methodSig.RetType);

            var paramsIncludeThis = new List<ParamDetail>();
            if (!methodSig.HasThis && !methodSig.ExplicitThis)
            {
                // static method, no this
            }
            else
            {
                // instance method, add this
                TypeSig thisType = MetaUtil.GetThisType(method);
                paramsIncludeThis.Add(new ParamDetail(null, InflateType(thisType), paramsIncludeThis.Count, true, "__this"));
            }
            int paramIndex = 0;
            foreach (var param in methodSig.Params)
            {
                ParamDef paramDef = _methodDef != null ? _methodDef.Parameters[paramIndex++].ParamDef : null;
                paramsIncludeThis.Add(new ParamDetail(paramDef, InflateType(param), paramsIncludeThis.Count, true, $"__p{paramsIncludeThis.Count}"));
            }
            _retTypeParam = new ParamDetail(_methodDef?.Parameters.ReturnParameter.ParamDef, _retType, -1, false, "__ret");
            _paramsIncludeThis = paramsIncludeThis.ToArray();
            _declaringType = InflateType(method.DeclaringType.ToTypeSig()).ToTypeDefOrRef();
            _uniqueName = GenerateMethodUniqueName();
        }

        public string FullName => _method.FullName;

        internal string UnsharedUniqueName => _uniqueName;
        public string UniqueName
        {
            get
            {
                var body = GlobalServices.Inst?.ReferenceSharing?.Canonicalize(_method);
                return body == null || ReferenceEquals(body, _method) ? _uniqueName : GlobalServices.Inst.MetadataService.GetMethodDetail(body).UnsharedUniqueName;
            }
        }

        public string VirtualMethodUniqueName => $"{_uniqueName}_virtual";

        public IMethod Method => _method;

        public MethodDef MethodDef => _methodDef;

        public GenericArgumentContext GAC => _gac;

        public bool IsGeneric => _isGeneric;

        public ModuleDef Module => _methodDef.Module;

        public ModuleDef ModuleOfMethodDef => _methodDef.Module;

        public string ModuleNameNotExt => _methodDef.Module.Assembly.Name;

        public TypeSig RetType => _retType;

        public ParamDetail RetTypeParam => _retTypeParam;

        public ParamDetail[] ParamsIncludeThis => _paramsIncludeThis;

        public TypeSig[] ParamTypesIncludeThis => _paramsIncludeThis.Select(p => p.Type).ToArray();

        public int ParamCountIncludeThis => _paramsIncludeThis.Length;

        public bool IsVoidReturn => MetaUtil.IsVoidType(_retType);

        public bool HasNotVoidReturn => !MetaUtil.IsVoidType(_retType);

        public bool IsStatic => _methodDef != null && _methodDef.IsStatic;

        public ITypeDefOrRef DeclaringType => _declaringType;

        public TypeDef DeclaringTypeDef => _methodDef?.DeclaringType;

        public bool IsNotVirtualOrSealed => !_methodDef.IsVirtual || _methodDef.IsFinal || _methodDef.DeclaringType.IsSealed;

        public bool ShouldGenerateVirtualMethod => _methodDef != null && MetaUtil.IsValueType(_methodDef.DeclaringType.ToTypeSig()) && !IsStatic;

        public TypeSig InflateType(TypeSig type)
        {
            if (!_isGeneric)
            {
                return type;
            }
            return MetaUtil.Inflate(type, _gac);
        }

        public ITypeDefOrRef InflateType(ITypeDefOrRef type)
        {
            if (!_isGeneric)
            {
                return type;
            }
            var result = MetaUtil.Inflate(type.ToTypeSig(), _gac).ToTypeDefOrRef();
            _originalTokens[result] = type.MDToken.Raw;
            return result;
        }

        public IMethod InflateMethod(IMethod method)
        {
            if (!_isGeneric) return method;
            var result = MetaUtil.InflateMethod(method, _gac);
            _originalTokens[result] = method.MDToken.Raw;
            return result;
        }

        public MethodSig InflateMethodSig(MethodSig methodSig)
        {
            return !_isGeneric ? methodSig : MetaUtil.InflateMethodSig(methodSig, _gac);
        }

        public IField InflateField(IField field)
        {
            if (!_isGeneric) return field;
            var result = MetaUtil.InflateField(field, _gac);
            _originalTokens[result] = field.MDToken.Raw;
            return result;
        }
        private readonly Dictionary<object, uint> _originalTokens = new Dictionary<object, uint>();
        public uint GetMetadataToken(IMDTokenProvider value)
        {
            if (_originalTokens.TryGetValue(value, out uint token))
                return token;
            if (value is IMemberDef definition && definition.Module != Module)
                throw new InvalidOperationException($"Foreign definition {definition} cannot be resolved in {Module.Name} from {FullName}");
            return value.MDToken.Raw;
        }
        public string WithMethodContext(string args, string context) => IsGeneric ? (args.Length == 0 ? context : args + ", " + context) : args;

        private string CreateFullQualifiedMethodName()
        {
            var result = new StringBuilder();
            NameUtil.AppendFullQualifiedTypeName(result, _retType);
            result.Append(ModuleNameNotExt);
            result.Append('_');
            NameUtil.AppendFullQualifiedTypeName(result, _declaringType.ToTypeSig());
            result.Append('_');
            result.Append(_methodDef.Name);
            if (_method is MethodSpec methodSpec)
            {
                var gis = methodSpec.GenericInstMethodSig;
                result.Append('<');
                foreach (var ga in gis.GenericArguments)
                {
                    result.Append(',');
                    NameUtil.AppendFullQualifiedTypeName(result, ga);
                }
                result.Append('>');
            }
            result.Append('(');
            foreach (var param in _paramsIncludeThis)
            {
                NameUtil.AppendFullQualifiedTypeName(result, param.Type);
                result.Append(',');
            }
            result.Append(')');
            return result.ToString();
        }

        private string GenerateMethodUniqueName()
        {
            if (_methodDef == null)
            {
                return "__impossible method__";
            }
            var result = new StringBuilder();

            NameUtil.AppendFullQualifiedTypeName(result, _retType);
            result.Append(ModuleNameNotExt);
            result.Append('_');
            TypeDef typeDef = _methodDef.DeclaringType;
            result.Append(typeDef.FullName);
            result.Append('_');
            result.Append(_methodDef.Name);
            result.Append('_');
            result.Append(_methodDef.MDToken.ToInt32().ToString("X8"));
            result.Append('_');
            result.Append(HashUtil.CreateMd5Hash(CreateFullQualifiedMethodName()));
            return NameUtil.StandardizeName(result.ToString());
        }

        public bool UsesStatusOut => ReturnProtocol.UsesStatusOut(_retType);
        private string OutputParameter => MethodGenerationUtil.GetAbiRelaxedTypeName(_retType) + "* __aot_ret";
        private string WithOutput(string args) => UsesStatusOut ? (args.Length == 0 ? OutputParameter : args + ", " + OutputParameter) : args;

        public string CreateMethodParameters()
        {
            var typeNameService = GlobalServices.Inst.TypeNameService;
            var paramList = _paramsIncludeThis.Select(param => $"{typeNameService.GetCppTypeNameAsFieldOrArgOrLoc(param.Type, TypeNameRelaxLevel.Exactly)} {param.Name}");
            //if (includeMethodInfo)
            //{
            //    paramList = paramList.Append($"{ConstStrings.MethodInfoPtrTypeName} {ConstStrings.MethodInfoParameterName}");
            //}
            return WithOutput(WithMethodContext(string.Join(", ", paramList), "const leanclr::metadata::RtMethodInfo* __aot_method"));
        }

        public string GenerateMethodDeclaring(string overrideMethodName = null)
        {
            string attributes = _methodDef != null && (_methodDef.ImplAttributes & MethodImplAttributes.NoInlining) != 0 ? "LEANCLR_CODEGEN_NOINLINE " : "";
            return attributes + GenerateSignature(overrideMethodName ?? _uniqueName);
        }

        internal string GenerateSignature(string name)
        {
            return $"{(UsesStatusOut ? "leanclr::RtErr" : MethodGenerationUtil.GetResultTypeName(_retType))} {name}({CreateMethodParameters()}){ConstStrings.CppFunctionNoexcept}";
        }

        public string GenerateVirtualMethodDeclaring()
        {
            return GenerateMethodDeclaring(VirtualMethodUniqueName);
        }

        public string CreateMethodFunctionTypedefStatement(string cppTypedefName)
        {
            return $"typedef {CreateMethodFunctionTypeDefine(cppTypedefName)}";
        }

        public string CreateRelaxMethodFunctionTypedefStatement(string cppTypedefName)
        {
            return $"typedef {CreateRelaxMethodFunctionTypeDefine(cppTypedefName)}";
        }

        public string DispatchEntry(bool virtualCall)
        {
            string target = virtualCall && ShouldGenerateVirtualMethod ? VirtualMethodUniqueName : UniqueName;
            return $"leanclr::codegen::DispatchEntry<&{target}, {CreateRelaxMethodFunctionPointerTypeForCast()}>::pointer()";
        }

        public string CreateRelaxMethodFunctionPointerTypeForCast(bool? genericContext = null, bool? lightweight = null, bool? packedInt32 = null, bool? statusOut = null, bool skipThis = false)
        {
            return CreateMethodFunctionPointerType(TypeNameRelaxLevel.AbiRelaxed, genericContext, lightweight, packedInt32, statusOut, skipThis);
        }

        public string CreateInvokerTargetType()
        {
            return CreateMethodFunctionPointerType(TypeNameRelaxLevel.Exactly, null, null, null, null, false);
        }

        private string CreateMethodFunctionPointerType(TypeNameRelaxLevel parameterTypes, bool? genericContext, bool? lightweight, bool? packedInt32,
            bool? statusOut, bool skipThis)
        {
            var sb = new StringBuilder();
            bool output = ReturnProtocol.UsesStatusOut(_retType, statusOut ?? (!lightweight.HasValue && GlobalServices.Inst.Config.StatusOutAotReturns));
            sb.Append(output ? "leanclr::RtErr" : MethodGenerationUtil.GetResultTypeName(_retType, lightweight, packedInt32));
            sb.Append(" (*)(");
            bool first = true;
            foreach (var param in _paramsIncludeThis.Skip(skipThis ? 1 : 0))
            {
                if (first)
                    first = false;
                else
                    sb.Append(", ");
                // Boxed interface receivers and unboxed value type receivers
                // share the same erased pointer signature at indirect sites.
                string abi = MethodGenerationUtil.GetCppTypeNameAsFieldOrArgOrLoc(param.Type, parameterTypes);
                sb.Append(abi.EndsWith("*", StringComparison.Ordinal) ? "void*" : abi);
            }
            if (genericContext ?? IsGeneric) { sb.Append((first ? "" : ", ") + "const leanclr::metadata::RtMethodInfo*"); first = false; }
            if (output) sb.Append((first ? "" : ", ") + MethodGenerationUtil.GetAbiRelaxedTypeName(_retType) + "*");
            sb.Append(')');
            sb.Append(ConstStrings.CppFunctionNoexcept);
            return sb.ToString();
        }

        public string CreateMethodFunctionTypeDefineWithoutName(bool? lightweight = null)
        {
            return CreateMethodFunctionTypeDefine("", lightweight);
        }

        public string CreateNativeMethodFunctionTypeDefine(string cppTypedefName, bool noexcept)
        {
            StringBuilder sb = new StringBuilder();
            sb.Append(MethodGenerationUtil.GetCppTypeNameAsFieldOrArgOrLoc(_retType, TypeNameRelaxLevel.AbiRelaxed));
            sb.Append($" (*{cppTypedefName})(");
            bool first = true;
            foreach (var param in _paramsIncludeThis)
            {
                if (first)
                    first = false;
                else
                {
                    sb.Append(", ");
                }
                sb.Append(MethodGenerationUtil.GetExactTypeName(param.Type));
            }
            sb.Append(')');
            if (noexcept)
            {
                sb.Append(ConstStrings.CppFunctionNoexcept);
            }
            return sb.ToString();
        }

        private string CreateMethodFunctionTypeDefine(string cppTypedefName, bool? lightweight = null)
        {
            StringBuilder sb = new StringBuilder();
            sb.Append(MethodGenerationUtil.GetResultTypeName(_retType, lightweight));
            sb.Append($" (*{cppTypedefName})(");
            bool first = true;
            foreach (var param in _paramsIncludeThis)
            {
                if (first)
                    first = false;
                else
                {
                    sb.Append(", ");
                }
                sb.Append(MethodGenerationUtil.GetExactTypeName(param.Type));
            }
            if (IsGeneric) sb.Append((first ? "" : ", ") + "const leanclr::metadata::RtMethodInfo*");
            sb.Append(')');
            sb.Append(ConstStrings.CppFunctionNoexcept);
            return sb.ToString();
        }

        private string CreateRelaxMethodFunctionTypeDefine(string cppTypedefName)
        {
            StringBuilder sb = new StringBuilder();
            sb.Append(MethodGenerationUtil.GetResultTypeName(_retType));
            sb.Append($" (*{cppTypedefName})(");
            bool first = true;
            foreach (var param in _paramsIncludeThis)
            {
                if (first)
                    first = false;
                else
                {
                    sb.Append(", ");
                }
                sb.Append(MethodGenerationUtil.GetCppTypeNameAsFieldOrArgOrLoc(param.Type, TypeNameRelaxLevel.AbiRelaxed));
            }
            if (IsGeneric) sb.Append((first ? "" : ", ") + "const leanclr::metadata::RtMethodInfo*");
            sb.Append(')');
            sb.Append(ConstStrings.CppFunctionNoexcept);
            return sb.ToString();
        }

        public string CreateOverrideRetTypeRelaxMethodFunctionTypeDefine(string cppTypedefName, string retType)
        {
            StringBuilder sb = new StringBuilder();
            sb.Append($"{retType}");
            sb.Append($" (*{cppTypedefName})(");
            bool first = true;
            foreach (var param in _paramsIncludeThis)
            {
                if (first)
                    first = false;
                else
                {
                    sb.Append(", ");
                }
                sb.Append(MethodGenerationUtil.GetExactTypeName(param.Type));
            }
            sb.Append(')');
            sb.Append(ConstStrings.CppFunctionNoexcept);
            return sb.ToString();
        }
    }
}
