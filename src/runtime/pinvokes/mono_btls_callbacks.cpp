#include "mono_btls.h"

#if defined(LEANCLR_ENABLE_MONO_BTLS)
#include <cstring>
#include <type_traits>
#include "metadata/metadata_name.h"
#include "metadata/module_def.h"
#include "utils/string_builder.h"
#include "vm/execution.h"
#include "vm/method.h"
#include "vm/rt_exception.h"
#include "vm/runtime.h"
#endif

namespace leanclr::mono
{
#if defined(LEANCLR_ENABLE_MONO_BTLS)
namespace
{
using interp::RtStackObject;

template <class T>
static RtStackObject native_argument(T value)
{
    RtStackObject arg{};
    if constexpr (std::is_pointer_v<T>)
        arg.ptr = value;
    else if constexpr (sizeof(T) <= sizeof(int32_t))
        arg.i32 = value;
    else
        arg.i64 = value;
    return arg;
}

// Mono carries each callback's owner as a GCHandle in the first argument.
// Its callback methods are static. The ABI adapters are fixed native
// code and work even when the BCL is interpreted. Invocation never uses an
// executable trampoline or a function pointer cast to call managed code.
template <int Kind, class Return, Return Failure, class... Args>
struct Callback
{
    static inline const metadata::RtMethodInfo* managed = nullptr;

    static Return LEANCLR_PINVOKE_CALL_CDECL invoke(Args... value)
    {
        if (!vm::context.owns || !managed)
            return Failure;
        const RtStackObject args[] = {native_argument(value)...};
        RtStackObject result{};
        auto status = vm::Runtime::invoke_stackobject_arguments_without_run_cctor(managed, args, &result);
        if (status.is_err())
        {
            auto* error = vm::Exception::get_and_clear_current_exception();
            if (error)
                (void)vm::Exception::report_unhandled_exception(error);
            return Failure;
        }
        if constexpr (sizeof(Return) <= sizeof(int32_t))
            return result.i32;
        else
            return result.i64;
    }

    static metadata::RtNativeMethodPointer bind(const metadata::RtMethodInfo* method)
    {
        if (managed && managed != method)
            return nullptr;
        managed = method;
        return reinterpret_cast<metadata::RtNativeMethodPointer>(&invoke);
    }
};

using Read = Callback<0, int32_t, -1, void*, void*, int32_t, int32_t*>;
using Write = Callback<1, int32_t, -1, void*, void*, int32_t>;
using Control = Callback<2, int64_t, 0, void*, int32_t, int64_t>;
using Verify = Callback<3, int32_t, 0, void*, int32_t, void*>;
using Select = Callback<4, int32_t, 0, void*, int32_t, void*, void*>;
using ServerName = Callback<5, int32_t, 0, void*>;
using FindSubject = Callback<6, int32_t, 0, void*, void*, void**>;
using PrintErrors = Callback<7, int32_t, 0, void*, void*, void*>;
} // namespace
#endif

metadata::RtNativeMethodPointer get_btls_callback(const metadata::RtMethodInfo* method)
{
#if defined(LEANCLR_ENABLE_MONO_BTLS)
    if (!btls_is_available() || vm::Method::is_instance(method) || method->generic_method || std::strcmp(method->parent->image->get_name_no_ext(), "System") ||
        std::strcmp(method->parent->namespaze, "Mono.Btls"))
        return nullptr;
    utils::Utf8StringBuilder signature;
    auto result = metadata::MetadataName::append_method_full_name_with_params(signature, method, metadata::TypeNameFormat::InternalName);
    if (result.is_err())
        return nullptr;
    const auto element_type = method->return_type->ele_type;
    const auto* name = signature.get_const_chars();
    if (element_type == metadata::RtElementType::I8 &&
        !std::strcmp(name, "Mono.Btls.MonoBtlsBioMono::Control(System.IntPtr,Mono.Btls.MonoBtlsBioMono/ControlCommand,System.Int64)"))
        return Control::bind(method);
    if (element_type != metadata::RtElementType::I4)
        return nullptr;
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsBioMono::OnRead(System.IntPtr,System.IntPtr,System.Int32,System.Int32&)"))
        return Read::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsBioMono::OnWrite(System.IntPtr,System.IntPtr,System.Int32)"))
        return Write::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsSslCtx::NativeVerifyCallback(System.IntPtr,System.Int32,System.IntPtr)"))
        return Verify::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsSslCtx::NativeSelectCallback(System.IntPtr,System.Int32,System.IntPtr,System.IntPtr)"))
        return Select::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsSslCtx::NativeServerNameCallback(System.IntPtr)"))
        return ServerName::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsX509LookupMono::OnGetBySubject(System.IntPtr,System.IntPtr,System.IntPtr&)"))
        return FindSubject::bind(method);
    if (!std::strcmp(name, "Mono.Btls.MonoBtlsSsl::PrintErrorsCallback(System.IntPtr,System.IntPtr,System.IntPtr)"))
        return PrintErrors::bind(method);
#else
    (void)method;
#endif
    return nullptr;
}
} // namespace leanclr::mono
