#include "bcl/coreclr-net10/managed_layouts.h"
#include "system_datetime.h"

#include "interp/eval_stack_op.h"
#include "platform/rt_time.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(LEANCLR_PLATFORM_WIN)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winternl.h>
#endif

namespace leanclr
{
namespace intrinsics
{

RtResult<uint64_t> SystemDateTime::utc_now() noexcept
{
    constexpr uint64_t UNIX_EPOCH_TICKS = 621355968000000000ULL;
    constexpr uint64_t KIND_UTC = 0x4000000000000000ULL;
    uint64_t ticks = UNIX_EPOCH_TICKS + static_cast<uint64_t>(os::Time::get_ticks_100nanos());
    RET_OK(ticks | KIND_UTC);
}

/// @intrinsic: System.DateTime::get_UtcNow()
static RtResultVoid utc_now_invoker(metadata::RtManagedMethodPointer methodPtr, const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                    interp::RtStackObject* ret) noexcept
{
    (void)methodPtr;
    (void)method;
    (void)params;

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(uint64_t, date_data, SystemDateTime::utc_now());
    interp::EvalStackOp::set_return(ret, date_data);
    RET_VOID_OK();
}

RtResult<bool> supports_leap_seconds() noexcept
{
#if defined(LEANCLR_EXECUTION_FULL) && LEANCLR_PLATFORM_WIN
    static const bool supported = []
    {
        struct
        {
            BOOLEAN enabled;
            ULONG flags;
        } info{};
        return ::NtQuerySystemInformation(static_cast<SYSTEM_INFORMATION_CLASS>(206), &info, sizeof(info), nullptr) == 0 && info.enabled;
    }();
    RET_OK(supported);
#else
    RET_OK(false); // POSIX wall-clock timestamps exclude leap seconds.
#endif
}

#if defined(LEANCLR_EXECUTION_FULL)
static RtResultVoid leap_seconds_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject*,
                                         interp::RtStackObject* ret) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, supported, supports_leap_seconds());
    interp::EvalStackOp::set_return(ret, supported);
    RET_VOID_OK();
}
#endif

static vm::IntrinsicEntry s_intrinsic_entries_system_datetime[] = {
#if defined(LEANCLR_EXECUTION_FULL)
    {"System.DateTime::get_SystemSupportsLeapSeconds()", (vm::IntrinsicFunction)&supports_leap_seconds, leap_seconds_invoker},
#endif
    {"System.DateTime::get_UtcNow()", (vm::IntrinsicFunction)&SystemDateTime::utc_now, utc_now_invoker},
};

utils::Span<vm::IntrinsicEntry> SystemDateTime::get_intrinsic_entries() noexcept
{
    return utils::Span<vm::IntrinsicEntry>(s_intrinsic_entries_system_datetime, sizeof(s_intrinsic_entries_system_datetime) / sizeof(vm::IntrinsicEntry));
}

} // namespace intrinsics
} // namespace leanclr
