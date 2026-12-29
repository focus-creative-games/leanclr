#include "codegen/leanclr_common.h"
#include "icalls/interop.h"
#include "icalls/system_reflection_runtimeassembly.h"
#include "icalls/system_runtimetype.h"

using namespace leanclr;

int main()
{
    using codegen::invoke_native;
    auto nested = invoke_native(&icalls::SystemRuntimeType::get_nested_types_native, static_cast<vm::RtReflectionRuntimeType*>(nullptr), intptr_t{0}, 0, 0);
    if (!nested.is_err() || nested.unwrap_err() != RtErr::ArgumentNull)
        return 1;
    auto id = invoke_native(&icalls::SystemReflectionRuntimeAssembly::get_aot_id_internal, static_cast<vm::RtArray*>(nullptr));
    if (id.is_err() || id.unwrap())
        return 2;
    auto mode = invoke_native(&icalls::Interop::kernel32_set_thread_error_mode, 0u, static_cast<uint32_t*>(nullptr));
    if (!mode.is_err() || mode.unwrap_err() != RtErr::ArgumentNull)
        return 3;
    return 0;
}
