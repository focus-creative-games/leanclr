#include "bcl/adapter.h"
#include "numeric_invokers.h"
#include "numeric_api.h"
#include "runtime_features.h"
#include "trace_flags.h"
#include <cstdlib>
#include <string_view>
#include "pinvokes/coreclr_qcall.h"
#include "icalls/internal_call_stubs.h"
#include "intrinsics/intrinsic_stubs.h"
#include "vm/internal_calls.h"
#include "vm/intrinsics.h"
#include "vm/method.h"
#include "vm/class.h"
#include "metadata/module_def.h"
#include "intrinsics/system_numerics_vector.h"

namespace leanclr
{
namespace bcl
{
void Adapter::register_internal_calls()
{
    vm::InternalCalls::register_internal_call("System.Reflection.RuntimeAssembly::GetIsDynamic(System.IntPtr)", nullptr,
                                              ScalarInvoker<icalls::assembly_is_dynamic>::run);
    vm::InternalCalls::register_internal_call("System.Math::SinCos(System.Double,System.Double*,System.Double*)", nullptr,
                                              ScalarInvoker<icalls::sin_cos<double>>::run);
    vm::InternalCalls::register_internal_call("System.Math::FusedMultiplyAdd(System.Double,System.Double,System.Double)", nullptr,
                                              ScalarInvoker<icalls::fused_multiply_add<double>>::run);
    vm::InternalCalls::register_internal_call("System.Math::Log2(System.Double)", nullptr, ScalarInvoker<icalls::log2<double>>::run);
    vm::InternalCalls::register_internal_call("System.MathF::SinCos(System.Single,System.Single*,System.Single*)", nullptr,
                                              ScalarInvoker<icalls::sin_cos<float>>::run);
    vm::InternalCalls::register_internal_call("System.MathF::FusedMultiplyAdd(System.Single,System.Single,System.Single)", nullptr,
                                              ScalarInvoker<icalls::fused_multiply_add<float>>::run);
    vm::InternalCalls::register_internal_call("System.MathF::Log2(System.Single)", nullptr, ScalarInvoker<icalls::log2<float>>::run);
    utils::Vector<vm::InternalCallEntry> entries;
    icalls::InternalCallStubs::get_internal_call_entries(entries);
    for (auto& entry : entries)
        vm::InternalCalls::register_internal_call(entry.name, entry.func, entry.invoker);

    utils::Vector<vm::NewobjInternalCallEntry> newobjEntries;
    icalls::InternalCallStubs::get_newobj_internal_call_entries(newobjEntries);
    for (auto& entry : newobjEntries)
        vm::InternalCalls::register_newobj_internal_call(entry.name, entry.invoker);
}

static RtResultVoid hardware_unavailable(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject*,
                                         interp::RtStackObject* ret) noexcept
{
    interp::EvalStackOp::set_return(ret, int32_t{0});
    RET_VOID_OK();
}

static RtResultVoid hardware_not_supported(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject*,
                                           interp::RtStackObject*) noexcept
{
    RET_ERR(RtErr::NotSupported);
}

template <typename To, typename From>
static const vm::IntrinsicRegistry* native_conversion() noexcept
{
    constexpr auto fn = intrinsics::convert_to_integer_native<To, From>;
    static const vm::IntrinsicRegistry entry{reinterpret_cast<vm::IntrinsicFunction>(fn), ScalarInvoker<fn>::run};
    return &entry;
}

template <typename From>
static const vm::IntrinsicRegistry* resolve_native_conversion(metadata::RtElementType target) noexcept
{
    using metadata::RtElementType;
    switch (target)
    {
    case RtElementType::I1:
        return native_conversion<int8_t, From>();
    case RtElementType::U1:
        return native_conversion<uint8_t, From>();
    case RtElementType::I2:
        return native_conversion<int16_t, From>();
    case RtElementType::Char:
    case RtElementType::U2:
        return native_conversion<uint16_t, From>();
    case RtElementType::I4:
        return native_conversion<int32_t, From>();
    case RtElementType::U4:
        return native_conversion<uint32_t, From>();
    case RtElementType::I8:
        return native_conversion<int64_t, From>();
    case RtElementType::U8:
        return native_conversion<uint64_t, From>();
    case RtElementType::I:
        return native_conversion<intptr_t, From>();
    case RtElementType::U:
        return native_conversion<uintptr_t, From>();
    default:
        return nullptr; // Preserve the managed INumberBase fallback.
    }
}

const vm::IntrinsicRegistry* Adapter::resolve_intrinsic(const metadata::RtMethodInfo* method)
{
    if (!method || !method->parent->image->is_corlib())
        return nullptr;
    const auto* owner = method->parent;
    if (method->generic_method && method->parameter_count == 1 && vm::Method::is_static(method) && std::strcmp(method->name, "ConvertToIntegerNative") == 0)
    {
        const auto* inst = method->generic_method->generic_context.method_inst;
        if (!inst || inst->generic_arg_count != 1 || method->return_type->ele_type != inst->generic_args[0]->ele_type)
            return nullptr;
        const auto& types = vm::Class::get_corlib_types();
        if (owner == types.cls_double && method->parameters[0]->ele_type == metadata::RtElementType::R8)
            return resolve_native_conversion<double>(method->return_type->ele_type);
        if (owner == types.cls_single && method->parameters[0]->ele_type == metadata::RtElementType::R4)
            return resolve_native_conversion<float>(method->return_type->ele_type);
    }
    while (owner->declaring_class)
        owner = owner->declaring_class;
    const char* ns = owner->namespaze;
    if (std::strcmp(ns, "System.Runtime.Intrinsics.X86") != 0 && std::strcmp(ns, "System.Runtime.Intrinsics.Arm") != 0 &&
        std::strcmp(ns, "System.Runtime.Intrinsics.Wasm") != 0)
        return nullptr;
    static const vm::IntrinsicRegistry unavailable{reinterpret_cast<vm::IntrinsicFunction>(intrinsics::SystemNumericsVector::get_is_hardware_accelerated),
                                                   hardware_unavailable};
    static const vm::IntrinsicRegistry unsupported{nullptr, hardware_not_supported};
    if (std::strcmp(method->name, "get_IsSupported") == 0 && vm::Method::is_static(method) && method->parameter_count == 0 &&
        method->return_type->ele_type == metadata::RtElementType::Boolean)
        return &unavailable;
    return &unsupported;
}

// Only opt in libraries with explicit native entry point registrations.
const char* Adapter::import_library(const char* name) noexcept
{
    char lower[96];
    size_t n = 0;
    for (; name[n]; ++n)
    {
        if (n == sizeof(lower))
            return nullptr;
        char ch = name[n];
        lower[n] = (ch >= 'A' && ch <= 'Z') ? ch + ('a' - 'A') : ch;
    }
    std::string_view dll(lower, n);
    if (n >= 4 && dll.substr(n - 4) == ".dll")
        dll.remove_suffix(4);
    if (dll == "qcall")
        return "qcall";
    if (dll == "bcrypt")
        return "bcrypt";
    if (dll == "kernel32" || dll.find("api-ms-win-core-") == 0)
        return "kernel32";
    if (dll == "advapi32" || dll.find("api-ms-win-security-") == 0)
        return "advapi32";
    return nullptr;
}

void Adapter::register_pinvokes()
{
    pinvokes::register_coreclr_qcall_pinvokes();
    pinvokes::register_cng_imports();
}

TraceFlags trace_flags{};

void Adapter::register_intrinsics()
{
    trace_flags = {std::getenv("LEANCLR_REFLECTION_TRACE") != nullptr, std::getenv("LEANCLR_DYNAMIC_TRACE") != nullptr,
                   std::getenv("LEANCLR_EXCEPTION_TRACE") != nullptr, std::getenv("LEANCLR_RUNTIMETYPE_TRACE") != nullptr};
    vm::Intrinsics::register_intrinsic("System.Double::MultiplyAddEstimate(System.Double,System.Double,System.Double)", nullptr,
                                       ScalarInvoker<icalls::fused_multiply_add<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Math::ReciprocalEstimate(System.Double)", nullptr, ScalarInvoker<intrinsics::reciprocal<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Math::ReciprocalSqrtEstimate(System.Double)", nullptr, ScalarInvoker<intrinsics::reciprocal_sqrt<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Single::MultiplyAddEstimate(System.Single,System.Single,System.Single)", nullptr,
                                       ScalarInvoker<icalls::fused_multiply_add<float>>::run);
    vm::Intrinsics::register_intrinsic("System.MathF::ReciprocalEstimate(System.Single)", nullptr, ScalarInvoker<intrinsics::reciprocal<float>>::run);
    vm::Intrinsics::register_intrinsic("System.MathF::ReciprocalSqrtEstimate(System.Single)", nullptr, ScalarInvoker<intrinsics::reciprocal_sqrt<float>>::run);
    vm::Intrinsics::register_intrinsic("System.Math::ScaleB(System.Double,System.Int32)", nullptr, ScalarInvoker<intrinsics::scale_b<double>>::run);
    vm::Intrinsics::register_intrinsic("System.MathF::ScaleB(System.Single,System.Int32)", nullptr, ScalarInvoker<intrinsics::scale_b<float>>::run);
    vm::Intrinsics::register_intrinsic("System.Runtime.CompilerServices.RuntimeFeature::get_IsDynamicCodeSupported()", nullptr,
                                       ScalarInvoker<intrinsics::dynamic_code_available>::run);
    vm::Intrinsics::register_intrinsic("System.Runtime.CompilerServices.RuntimeFeature::get_IsDynamicCodeCompiled()", nullptr,
                                       ScalarInvoker<intrinsics::dynamic_code_available>::run);
    utils::Vector<vm::IntrinsicEntry> intrinsicEntries;
    intrinsics::IntrinsicStubs::get_intrinsic_entries(intrinsicEntries);
    for (auto entry : intrinsicEntries)
        vm::Intrinsics::register_intrinsic(entry.name, entry.func, entry.invoker);
    utils::Vector<vm::NewobjIntrinsicEntry> newobjIntrinsicEntries;
    intrinsics::IntrinsicStubs::get_newobj_intrinsic_entries(newobjIntrinsicEntries);
    for (auto entry : newobjIntrinsicEntries)
        vm::Intrinsics::register_newobj_intrinsic(entry.name, entry.invoker);
}
} // namespace bcl
} // namespace leanclr
