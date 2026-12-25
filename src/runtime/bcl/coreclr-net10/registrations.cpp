#include "bcl/adapter.h"
#include "numeric_invokers.h"
#include "numeric_api.h"
#include "pinvokes/coreclr_qcall.h"
#include "icalls/internal_call_stubs.h"
#include "intrinsics/intrinsic_stubs.h"
#include "vm/internal_calls.h"
#include "vm/intrinsics.h"
#include "vm/method.h"
#include "metadata/module_def.h"
#include "intrinsics/system_numerics_vector.h"
#include <cmath>
#include <cstdint>
#include <limits>

namespace leanclr
{
namespace bcl
{
void Adapter::register_internal_calls()
{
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

template <typename TInt>
static TInt truncate_float_to_int(double value) noexcept
{
    if (std::isnan(value))
    {
        return static_cast<TInt>(0);
    }
    if constexpr (std::is_signed_v<TInt>)
    {
        const double min_val = static_cast<double>(std::numeric_limits<TInt>::min());
        const double max_val = static_cast<double>(std::numeric_limits<TInt>::max());
        if (value <= min_val)
            return std::numeric_limits<TInt>::min();
        if (value >= max_val)
            return std::numeric_limits<TInt>::max();
        return static_cast<TInt>(value);
    }
    else
    {
        const double max_val = static_cast<double>(std::numeric_limits<TInt>::max());
        if (value <= 0.0)
            return static_cast<TInt>(0);
        if (value >= max_val)
            return std::numeric_limits<TInt>::max();
        return static_cast<TInt>(value);
    }
}

static RtResultVoid convert_float_to_integer_native_common(const metadata::RtMethodInfo* method, double value, interp::RtStackObject* ret) noexcept
{
    if (!method || !method->generic_method || !method->generic_method->generic_context.method_inst ||
        method->generic_method->generic_context.method_inst->generic_arg_count != 1)
    {
        RET_ERR(RtErr::NotSupported);
    }
    const metadata::RtTypeSig* target = method->generic_method->generic_context.method_inst->generic_args[0];
    switch (target->ele_type)
    {
    case metadata::RtElementType::I1:
        interp::EvalStackOp::set_return(ret, static_cast<int32_t>(truncate_float_to_int<int8_t>(value)));
        RET_VOID_OK();
    case metadata::RtElementType::U1:
        interp::EvalStackOp::set_return(ret, static_cast<uint32_t>(truncate_float_to_int<uint8_t>(value)));
        RET_VOID_OK();
    case metadata::RtElementType::I2:
        interp::EvalStackOp::set_return(ret, static_cast<int32_t>(truncate_float_to_int<int16_t>(value)));
        RET_VOID_OK();
    case metadata::RtElementType::U2:
    case metadata::RtElementType::Char:
        interp::EvalStackOp::set_return(ret, static_cast<uint32_t>(truncate_float_to_int<uint16_t>(value)));
        RET_VOID_OK();
    case metadata::RtElementType::I4:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<int32_t>(value));
        RET_VOID_OK();
    case metadata::RtElementType::U4:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<uint32_t>(value));
        RET_VOID_OK();
    case metadata::RtElementType::I8:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<int64_t>(value));
        RET_VOID_OK();
    case metadata::RtElementType::U8:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<uint64_t>(value));
        RET_VOID_OK();
    case metadata::RtElementType::I:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<intptr_t>(value));
        RET_VOID_OK();
    case metadata::RtElementType::U:
        interp::EvalStackOp::set_return(ret, truncate_float_to_int<uintptr_t>(value));
        RET_VOID_OK();
    default:
        RET_ERR(RtErr::NotSupported);
    }
}

static RtResultVoid double_convert_to_integer_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method,
                                                             const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    double value = interp::EvalStackOp::get_param<double>(params, 0);
    return convert_float_to_integer_native_common(method, value, ret);
}

static RtResultVoid single_convert_to_integer_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method,
                                                             const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    float value = interp::EvalStackOp::get_param<float>(params, 0);
    return convert_float_to_integer_native_common(method, static_cast<double>(value), ret);
}

const vm::IntrinsicRegistry* Adapter::resolve_intrinsic(const metadata::RtMethodInfo* method)
{
    if (!method || !method->parent->image->is_corlib())
        return nullptr;
    if (vm::Method::is_static(method) && method->parameter_count == 1 && std::strcmp(method->name, "ConvertToIntegerNative") == 0 &&
        method->generic_method != nullptr && method->generic_method->generic_context.method_inst != nullptr &&
        method->generic_method->generic_context.method_inst->generic_arg_count == 1 && std::strcmp(method->parent->namespaze, "System") == 0)
    {
        if (std::strcmp(method->parent->name, "Double") == 0)
        {
            static const vm::IntrinsicRegistry double_conv{nullptr, double_convert_to_integer_native_invoker};
            return &double_conv;
        }
        if (std::strcmp(method->parent->name, "Single") == 0)
        {
            static const vm::IntrinsicRegistry single_conv{nullptr, single_convert_to_integer_native_invoker};
            return &single_conv;
        }
    }
    const auto* owner = method->parent;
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

void Adapter::register_pinvokes()
{
    pinvokes::register_coreclr_qcall_pinvokes();
}

void Adapter::register_intrinsics()
{
    vm::Intrinsics::register_intrinsic("System.Double::MultiplyAddEstimate(System.Double,System.Double,System.Double)", nullptr,
                                       ScalarInvoker<icalls::fused_multiply_add<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Math::ReciprocalEstimate(System.Double)", nullptr, ScalarInvoker<intrinsics::reciprocal<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Math::ReciprocalSqrtEstimate(System.Double)", nullptr, ScalarInvoker<intrinsics::reciprocal_sqrt<double>>::run);
    vm::Intrinsics::register_intrinsic("System.Single::MultiplyAddEstimate(System.Single,System.Single,System.Single)", nullptr,
                                       ScalarInvoker<icalls::fused_multiply_add<float>>::run);
    vm::Intrinsics::register_intrinsic("System.MathF::ReciprocalEstimate(System.Single)", nullptr, ScalarInvoker<intrinsics::reciprocal<float>>::run);
    vm::Intrinsics::register_intrinsic("System.MathF::ReciprocalSqrtEstimate(System.Single)", nullptr, ScalarInvoker<intrinsics::reciprocal_sqrt<float>>::run);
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
