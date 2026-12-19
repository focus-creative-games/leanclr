#include "bcl/coreclr-net10/managed_layouts.h"
#include "system_io_path.h"

#include "platform/rt_path.h"
#include "bcl/coreclr-net10/platform/kernel32.h"

namespace leanclr
{
namespace icalls
{

/// @icall: System.IO.Path::get_temp_path
RtResult<vm::RtString*> SystemIOPath::get_temp_path() noexcept
{
    RET_OK(os::Path::get_temp_path());
}

static RtResultVoid get_temp_path_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* /*params*/,
                                          interp::RtStackObject* ret) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtString*, s, SystemIOPath::get_temp_path());
    EvalStackOp::set_return(ret, s);
    RET_VOID_OK();
}

RtResult<uint32_t> SystemIOPath::get_temp_path_buffer(int32_t capacity, Utf16Char* buffer) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (capacity < 0)
        RET_ERR(RtErr::ArgumentOutOfRange);
    RET_OK(platform::Kernel32::get_temp_path(static_cast<uint32_t>(capacity), buffer));
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

#if defined(LEANCLR_EXECUTION_FULL)
static RtResultVoid temp_path_buffer_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                                             interp::RtStackObject* ret) noexcept
{
    auto capacity = EvalStackOp::get_param<uint32_t>(args, 0);
    auto buffer = EvalStackOp::get_param<Utf16Char*>(args, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(uint32_t, length, SystemIOPath::get_temp_path_buffer(static_cast<int32_t>(capacity), buffer));
    EvalStackOp::set_return(ret, length);
    RET_VOID_OK();
}
#endif

static vm::InternalCallEntry s_internal_call_entries_system_io_path[] = {
#if defined(LEANCLR_EXECUTION_FULL)
    {"System.IO.Path::<GetTempPath>g__GetTempPathW|62_0", nullptr, temp_path_buffer_invoker},
#endif
    {"System.IO.Path::get_temp_path", (vm::InternalCallFunction)&SystemIOPath::get_temp_path, get_temp_path_invoker},
};

utils::Span<vm::InternalCallEntry> SystemIOPath::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_io_path,
                                              sizeof(s_internal_call_entries_system_io_path) / sizeof(vm::InternalCallEntry));
}

} // namespace icalls
} // namespace leanclr
