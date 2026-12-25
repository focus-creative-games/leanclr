#include "bcl/coreclr-net10/managed_layouts.h"
#include "system_mathf.h"

#include <cmath>

#include "interp/eval_stack_op.h"

namespace leanclr
{
namespace intrinsics
{

RtResult<float> SystemMathF::round(float value) noexcept
{
    if (!std::isfinite(value))
    {
        RET_OK(value);
    }
    double d = static_cast<double>(value);
    double fl = std::floor(d);
    double diff = d - fl;
    if (diff < 0.5)
    {
        RET_OK(static_cast<float>(std::copysign(fl, d)));
    }
    if (diff > 0.5)
    {
        RET_OK(static_cast<float>(std::copysign(fl + 1.0, d)));
    }
    double half_even = (std::fmod(fl, 2.0) == 0.0) ? fl : (fl + 1.0);
    RET_OK(static_cast<float>(std::copysign(half_even, d)));
}

/// @intrinsic: System.MathF::Round(System.Single)
static RtResultVoid round_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                  interp::RtStackObject* ret) noexcept
{
    auto value = interp::EvalStackOp::get_param<float>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(float, result, SystemMathF::round(value));
    interp::EvalStackOp::set_return(ret, result);
    RET_VOID_OK();
}

static RtResultVoid multiply_add_f32_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                             interp::RtStackObject* ret) noexcept
{
    float left = interp::EvalStackOp::get_param<float>(params, 0);
    float right = interp::EvalStackOp::get_param<float>(params, 1);
    float addend = interp::EvalStackOp::get_param<float>(params, 2);
    interp::EvalStackOp::set_return(ret, std::fmaf(left, right, addend));
    RET_VOID_OK();
}

static RtResultVoid multiply_add_f64_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                             interp::RtStackObject* ret) noexcept
{
    double left = interp::EvalStackOp::get_param<double>(params, 0);
    double right = interp::EvalStackOp::get_param<double>(params, 1);
    double addend = interp::EvalStackOp::get_param<double>(params, 2);
    interp::EvalStackOp::set_return(ret, std::fma(left, right, addend));
    RET_VOID_OK();
}

static RtResultVoid reciprocal_f32_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                           interp::RtStackObject* ret) noexcept
{
    float x = interp::EvalStackOp::get_param<float>(params, 0);
    interp::EvalStackOp::set_return(ret, 1.0f / x);
    RET_VOID_OK();
}

static RtResultVoid reciprocal_sqrt_f32_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                interp::RtStackObject* ret) noexcept
{
    float x = interp::EvalStackOp::get_param<float>(params, 0);
    interp::EvalStackOp::set_return(ret, 1.0f / std::sqrt(x));
    RET_VOID_OK();
}

static RtResultVoid reciprocal_f64_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                           interp::RtStackObject* ret) noexcept
{
    double x = interp::EvalStackOp::get_param<double>(params, 0);
    interp::EvalStackOp::set_return(ret, 1.0 / x);
    RET_VOID_OK();
}

static RtResultVoid reciprocal_sqrt_f64_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                interp::RtStackObject* ret) noexcept
{
    double x = interp::EvalStackOp::get_param<double>(params, 0);
    interp::EvalStackOp::set_return(ret, 1.0 / std::sqrt(x));
    RET_VOID_OK();
}

static vm::IntrinsicEntry s_intrinsic_entries_system_mathf[] = {
    {"System.MathF::Round(System.Single)", (vm::IntrinsicFunction)&SystemMathF::round, round_invoker},
    {"System.Single::MultiplyAddEstimate(System.Single,System.Single,System.Single)", nullptr, multiply_add_f32_invoker},
    {"System.Double::MultiplyAddEstimate(System.Double,System.Double,System.Double)", nullptr, multiply_add_f64_invoker},
    {"System.MathF::FusedMultiplyAdd(System.Single,System.Single,System.Single)", nullptr, multiply_add_f32_invoker},
    {"System.Math::FusedMultiplyAdd(System.Double,System.Double,System.Double)", nullptr, multiply_add_f64_invoker},
    {"System.Single::ReciprocalEstimate(System.Single)", nullptr, reciprocal_f32_invoker},
    {"System.Single::ReciprocalSqrtEstimate(System.Single)", nullptr, reciprocal_sqrt_f32_invoker},
    {"System.Double::ReciprocalEstimate(System.Double)", nullptr, reciprocal_f64_invoker},
    {"System.Double::ReciprocalSqrtEstimate(System.Double)", nullptr, reciprocal_sqrt_f64_invoker},
};

utils::Span<vm::IntrinsicEntry> SystemMathF::get_intrinsic_entries() noexcept
{
    return utils::Span<vm::IntrinsicEntry>(s_intrinsic_entries_system_mathf, sizeof(s_intrinsic_entries_system_mathf) / sizeof(vm::IntrinsicEntry));
}

} // namespace intrinsics
} // namespace leanclr
