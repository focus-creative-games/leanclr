#pragma once
#include "core/rt_base.h"
#include <cmath>
#include <limits>
#include <type_traits>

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

template <class T>
inline T round_even(T value) noexcept
{
    if (!std::isfinite(value))
        return value;
    T integer;
    const T fraction = std::abs(std::modf(value, &integer));
    if (fraction > T{0.5} || (fraction == T{0.5} && std::fmod(integer, T{2}) != 0))
        return integer + std::copysign(T{1}, value);
    return integer;
}

template <class T>
inline RtResult<T> scale_b(T value, int32_t exponent) noexcept
{
    RET_OK(std::scalbn(value, exponent));
}

// Native conversions use the target's truncation semantics. Never cast an
// out-of-range floating value: it is undefined in C++ and can trap on Wasm.
template <typename To, typename From>
inline RtResult<To> convert_to_integer_native(From value) noexcept
{
    // Small integers narrow the low bits of an Int32 conversion.
    using Wide = std::conditional_t<(sizeof(To) < sizeof(int32_t)), int32_t, To>;
    constexpr From lower = static_cast<From>(std::numeric_limits<Wide>::min());
    constexpr From upper = static_cast<From>(std::numeric_limits<Wide>::max() / 2 + 1) * 2;
    if (value >= lower && value < upper)
        RET_OK(static_cast<To>(static_cast<Wide>(value)));
#if defined(_M_X64) || defined(__x86_64__) || defined(_M_IX86) || defined(__i386__)
    // CVTTSS2SI / CVTTSD2SI return the signed indefinite value on overflow.
    if constexpr (std::is_signed_v<Wide>)
        RET_OK(static_cast<To>(std::numeric_limits<Wide>::min()));
#endif
    if (!(value > 0))
        RET_OK(value == value ? static_cast<To>(std::numeric_limits<Wide>::min()) : To{0});
    RET_OK(static_cast<To>(std::numeric_limits<Wide>::max()));
}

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
