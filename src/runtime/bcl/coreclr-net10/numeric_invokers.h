#pragma once

#include "interp/eval_stack_op.h"
#include <cmath>

namespace leanclr::bcl::numeric
{
using interp::EvalStackOp;
using interp::RtStackObject;

template <typename T>
RtResultVoid sin_cos(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const RtStackObject* args, RtStackObject*) noexcept
{
    const T x = EvalStackOp::get_param<T>(args, 0);
    auto* sine = EvalStackOp::get_param<T*>(args, 1);
    auto* cosine = EvalStackOp::get_param<T*>(args, 2);
    if (!sine || !cosine)
        RET_ERR(RtErr::NullReference);
    *sine = std::sin(x);
    *cosine = std::cos(x);
    RET_VOID_OK();
}

// The estimate API permits a fused result. FusedMultiplyAdd requires single rounding.
template <typename T>
RtResultVoid fused_multiply_add(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const RtStackObject* args, RtStackObject* ret) noexcept
{
    const T result = std::fma(EvalStackOp::get_param<T>(args, 0), EvalStackOp::get_param<T>(args, 1), EvalStackOp::get_param<T>(args, 2));
    EvalStackOp::set_return(ret, result);
    RET_VOID_OK();
}

template <typename T>
RtResultVoid log2(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const RtStackObject* args, RtStackObject* ret) noexcept
{
    EvalStackOp::set_return(ret, std::log2(EvalStackOp::get_param<T>(args, 0)));
    RET_VOID_OK();
}

template <typename T>
RtResultVoid reciprocal(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const RtStackObject* args, RtStackObject* ret) noexcept
{
    EvalStackOp::set_return(ret, T{1} / EvalStackOp::get_param<T>(args, 0));
    RET_VOID_OK();
}

template <typename T>
RtResultVoid reciprocal_sqrt(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const RtStackObject* args, RtStackObject* ret) noexcept
{
    EvalStackOp::set_return(ret, T{1} / std::sqrt(EvalStackOp::get_param<T>(args, 0)));
    RET_VOID_OK();
}
} // namespace leanclr::bcl::numeric
