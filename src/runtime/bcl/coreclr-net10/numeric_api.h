#pragma once
#include "core/rt_base.h"
#include <cmath>

namespace leanclr::icalls
{
template <typename T>
inline RtResultVoid sin_cos(T x, T* sine, T* cosine) noexcept
{
    if (!sine || !cosine)
        RET_ERR(RtErr::NullReference);
    *sine = std::sin(x);
    *cosine = std::cos(x);
    RET_VOID_OK();
}

template <typename T, typename Pair>
inline RtResult<Pair> sin_cos_pair(T x) noexcept
{
    Pair result{};
    RET_ERR_ON_FAIL(sin_cos(x, &result.__field_0, &result.__field_1));
    RET_OK(result);
}

template <typename T>
inline RtResult<T> fused_multiply_add(T x, T y, T z) noexcept
{
    RET_OK(std::fma(x, y, z));
}

template <typename T>
inline RtResult<T> log2(T x) noexcept
{
    RET_OK(std::log2(x));
}
} // namespace leanclr::icalls

namespace leanclr::intrinsics
{
// MultiplyAddEstimate permits the same fused result as FusedMultiplyAdd.
using icalls::fused_multiply_add;

template <typename T>
inline RtResult<T> reciprocal(T x) noexcept
{
    RET_OK(T{1} / x);
}

template <typename T>
inline RtResult<T> reciprocal_sqrt(T x) noexcept
{
    RET_OK(T{1} / std::sqrt(x));
}
} // namespace leanclr::intrinsics
