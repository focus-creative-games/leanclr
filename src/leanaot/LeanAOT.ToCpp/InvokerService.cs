using dnlib.DotNet;
using LeanAOT.Core;
using System.Text;

namespace LeanAOT.ToCpp
{
    public class MethodInvokerInfo
    {
        public string name;
        public IMethod method;
    }

    public class InvokerService
    {
        private readonly MetadataService _metadataService;
        private readonly Dictionary<string, MethodInvokerInfo> _methodInvokerInfos;
        private readonly Dictionary<string, MethodInvokerInfo> _virtualMethodInvokerInfos;

        public InvokerService(MetadataService metadataService)
        {
            _metadataService = metadataService;
            _methodInvokerInfos = new Dictionary<string, MethodInvokerInfo>();
            _virtualMethodInvokerInfos = new Dictionary<string, MethodInvokerInfo>();
        }

        public List<MethodInvokerInfo> GetNotVirtualInvokers()
        {
            return _methodInvokerInfos.Values.ToList();
        }

        public List<MethodInvokerInfo> GetVirtualInvokers()
        {
            return _virtualMethodInvokerInfos.Values.ToList();
        }

        public MethodInvokerInfo GetInvoker(IMethod method)
        {
            var body = GlobalServices.Inst.ReferenceSharing?.Canonicalize(method) ?? method;
            var bodyDetail = _metadataService.GetMethodDetail(body);
            string hash = HashUtil.CreateMd5Hash(bodyDetail.CreateInvokerTargetType());
            string invokerName = $"leanclr_generated_invoke_method_{hash}";
            if (_methodInvokerInfos.TryGetValue(invokerName, out var info))
            {
                return info;
            }
            var newInfo = new MethodInvokerInfo
            {
                name = invokerName,
                method = body,
            };
            _methodInvokerInfos[invokerName] = newInfo;
            return newInfo;
        }
    }
}
