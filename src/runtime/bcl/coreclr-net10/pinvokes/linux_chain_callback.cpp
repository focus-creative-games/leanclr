#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
#include "linux_crypto.h"
#include "interp/eval_stack_op.h"
#include "metadata/module_def.h"
#include "vm/class.h"
#include "vm/pinvoke.h"
#include "vm/runtime.h"
#include <openssl/x509_vfy.h>

namespace leanclr::pinvokes
{
namespace
{
using VerifyCallback = int32_t (*)(int32_t, X509_STORE_CTX*);
extern "C" int32_t CryptoNative_X509StoreCtxSetVerifyCallback(X509_STORE_CTX*, VerifyCallback, void*);

int method_slot()
{
    static const int index = X509_STORE_CTX_get_ex_new_index(0, nullptr, nullptr, nullptr, nullptr);
    return index;
}

int32_t verify(int32_t preverified, X509_STORE_CTX* chain)
{
    auto* target = static_cast<const metadata::RtMethodInfo*>(X509_STORE_CTX_get_ex_data(chain, method_slot()));
    if (!target)
        return 0;
    interp::RtStackObject args[2]{}, ret{};
    args[0].i32 = preverified;
    args[1].ptr = chain;
    auto status = vm::Runtime::invoke_stackobject_arguments_without_run_cctor(target, args, &ret);
    return status.is_ok() ? ret.i32 : 0;
}

RtResultVoid install(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* binding, const interp::RtStackObject* args,
                     interp::RtStackObject* ret) noexcept
{
    auto* chain = interp::EvalStackOp::get_param<X509_STORE_CTX*>(args, 0);
    auto* target = interp::EvalStackOp::get_param<metadata::RtMethodInfo*>(args, 1);
    if (!chain || method_slot() < 0)
        RET_ERR(RtErr::InvalidOperation);
    if (target)
    {
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(
            metadata::RtClass*, klass,
            binding->parent->image->get_class_by_name2("System.Security.Cryptography.X509Certificates", "OpenSslX509ChainProcessor", false, true));
        RET_ERR_ON_FAIL(vm::Class::initialize_methods(klass));
        if (target != vm::Class::get_method_for_name(klass, "VerifyCallback", 2, false))
            RET_ERR(RtErr::NotSupported);
    }
    if (!X509_STORE_CTX_set_ex_data(chain, method_slot(), target))
        RET_ERR(RtErr::OutOfMemory);
    ret->i32 = CryptoNative_X509StoreCtxSetVerifyCallback(chain, target ? verify : nullptr, args[2].ptr);
    RET_VOID_OK();
}
} // namespace

void register_linux_chain_callback()
{
    vm::PInvokes::register_pinvoke("[System.Security.Cryptography]Interop/Crypto::<CryptoNative_X509StoreCtxSetVerifyCallback>g____PInvoke|492_0", nullptr,
                                   install);
}
} // namespace leanclr::pinvokes
#endif
