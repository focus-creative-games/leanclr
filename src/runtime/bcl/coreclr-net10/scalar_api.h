#pragma once
#include "intrinsics/system_sr.h"
#include "icalls/system_environment.h"
#include "intrinsics/system_string.h"
#include "intrinsics/system_array.h"
#include "intrinsics/system_buffer.h"
#include "intrinsics/system_runtimetype.h"
#include "intrinsics/system_datetime.h"
#include "intrinsics/system_runtime_compilerservices_yieldawaiter.h"
#include <type_traits>
#include <cstring>

namespace leanclr::intrinsics
{
inline RtResult<bool> string_not_equal(vm::RtString* lhs, vm::RtString* rhs) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, equal, SystemString::equals(lhs, rhs));
    RET_OK(!equal);
}

inline RtResult<bool> contains_ordinal(vm::RtString* str, vm::RtString* value) noexcept
{
    return SystemString::contains(str, value, 4);
}

inline RtResultVoid clear_array(vm::RtArray* array) noexcept
{
    return SystemArray::clear(array);
}

inline RtResultVoid clear_range(vm::RtArray* array, int32_t start, int32_t length) noexcept
{
    return SystemArray::clear(array, start, length);
}

inline RtResultVoid signed_memory_copy(void* source, void* dest, int64_t size, int64_t count) noexcept
{
    if (size < 0 || count < 0)
        RET_ERR(RtErr::ArgumentOutOfRange);
    return SystemBuffer::memory_copy(source, dest, static_cast<uint64_t>(size), static_cast<uint64_t>(count));
}

inline RtResult<vm::RtObject*> create_default(vm::RtReflectionRuntimeType* type, bool, bool) noexcept
{
    return SystemRuntimeType::create_instance(type);
}

inline RtResult<bool> yield_completed(void*) noexcept
{
    return SystemRuntimeCompilerServicesYieldAwaiter::get_is_completed();
}

template <class T>
inline RtResult<T> date_time_utc_now() noexcept
{
    static_assert(sizeof(T) == sizeof(uint64_t) && std::is_trivially_copyable_v<T>);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(uint64_t, ticks, SystemDateTime::utc_now());
    T result{};
    std::memcpy(&result, &ticks, sizeof(result));
    RET_OK(result);
}
} // namespace leanclr::intrinsics

namespace leanclr::icalls
{
// These checks have no side effects in the runtime's managed Emit implementation.
inline RtResultVoid ensure_dynamic_code_supported() noexcept
{
    RET_VOID_OK();
}

template <class... Args>
inline RtResultVoid environment_fail_fast(Args...) noexcept
{
    return SystemEnvironment::fail_fast();
}
} // namespace leanclr::icalls

namespace leanclr::intrinsics
{
// Keep the same resource-key behavior as the runtime SR.Format override.
template <class... Args>
inline RtResult<vm::RtString*> format_resource(vm::RtString* format, Args...) noexcept
{
    return SystemSR::format(format);
}

template <class... Args>
inline RtResult<vm::RtString*> format_resource_provider(vm::RtObject*, vm::RtString* format, Args...) noexcept
{
    return SystemSR::format(format);
}
} // namespace leanclr::intrinsics
