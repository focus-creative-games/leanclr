#pragma once
#include "core/rt_base.h"
#include <type_traits>
#if defined(LEANCLR_EXECUTION_FULL) && defined(_MSC_VER)
#include <intrin.h>
#endif

namespace leanclr::intrinsics
{
template <typename T>
inline RtResult<T> exchange_add(T* location, T value) noexcept
{
    if (!location)
        RET_ERR(RtErr::NullReference);
#if defined(LEANCLR_EXECUTION_FULL) && defined(_MSC_VER)
    if constexpr (sizeof(T) == 4)
        RET_OK(static_cast<T>(_InterlockedExchangeAdd(reinterpret_cast<volatile long*>(location), value)));
    else
        RET_OK(static_cast<T>(_InterlockedExchangeAdd64(reinterpret_cast<volatile __int64*>(location), value)));
#elif defined(LEANCLR_EXECUTION_FULL)
    RET_OK(__atomic_fetch_add(location, value, __ATOMIC_SEQ_CST));
#else
    using U = std::make_unsigned_t<T>;
    const T old = *location;
    *location = static_cast<T>(static_cast<U>(old) + static_cast<U>(value));
    RET_OK(old);
#endif
}

template <typename T>
inline RtResult<T> interlocked_add(T* location, T value) noexcept
{
    using U = std::make_unsigned_t<T>;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(T, old, exchange_add(location, value));
    RET_OK(static_cast<T>(static_cast<U>(old) + static_cast<U>(value)));
}

template <typename T>
inline RtResult<T> exchange_narrow(T* location, T value) noexcept
{
    if (!location)
        RET_ERR(RtErr::NullReference);
#if defined(LEANCLR_EXECUTION_FULL) && defined(_MSC_VER)
    if constexpr (sizeof(T) == 1)
        RET_OK(static_cast<T>(_InterlockedExchange8(reinterpret_cast<volatile char*>(location), value)));
    else
        RET_OK(static_cast<T>(_InterlockedExchange16(reinterpret_cast<volatile short*>(location), value)));
#elif defined(LEANCLR_EXECUTION_FULL)
    RET_OK(__atomic_exchange_n(location, value, __ATOMIC_SEQ_CST));
#else
    const T old = *location;
    *location = value;
    RET_OK(old);
#endif
}

template <typename T>
inline RtResult<T> compare_exchange_narrow(T* location, T value, T comparand) noexcept
{
    if (!location)
        RET_ERR(RtErr::NullReference);
#if defined(LEANCLR_EXECUTION_FULL) && defined(_MSC_VER)
    if constexpr (sizeof(T) == 1)
        RET_OK(static_cast<T>(_InterlockedCompareExchange8(reinterpret_cast<volatile char*>(location), value, comparand)));
    else
        RET_OK(static_cast<T>(_InterlockedCompareExchange16(reinterpret_cast<volatile short*>(location), value, comparand)));
#elif defined(LEANCLR_EXECUTION_FULL)
    __atomic_compare_exchange_n(location, &comparand, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    RET_OK(comparand);
#else
    const T old = *location;
    if (old == comparand)
        *location = value;
    RET_OK(old);
#endif
}
} // namespace leanclr::intrinsics
