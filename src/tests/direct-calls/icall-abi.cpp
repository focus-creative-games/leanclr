#include "codegen/leanclr_common.h"
#include "icalls/interop.h"
#include "icalls/system_reflection_runtimeassembly.h"
#include "icalls/system_runtimetype.h"

using namespace leanclr;

struct FieldHandle
{
    intptr_t value;
};

struct ExplicitHandle
{
    intptr_t value;

    explicit ExplicitHandle(intptr_t raw) : value(raw + 1)
    {
    }
};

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
    metadata::RtFieldInfo field{};
    FieldHandle input{reinterpret_cast<intptr_t>(&field)};
    const metadata::RtFieldInfo* field_ptr = &field;
    auto opaque = codegen::native_arg<void**>(&field_ptr);
    if (reinterpret_cast<const void*>(opaque) != &field_ptr)
        return 4;
    auto native_handle = codegen::adapt_runtime_result<FieldHandle>(RtResult<const metadata::RtFieldInfo*>::Ok(&field));
    if (native_handle.is_err() || native_handle.unwrap().value != input.value)
        return 5;
    auto missing_handle = codegen::adapt_runtime_result<FieldHandle>(RtResult<intptr_t>::Err(RtErr::ArgumentNull));
    if (missing_handle.is_ok() || missing_handle.unwrap_err() != RtErr::ArgumentNull)
        return 6;
    auto converted = codegen::adapt_runtime_result<ExplicitHandle>(RtResult<intptr_t>::Ok(42));
    if (converted.is_err() || converted.unwrap().value != 43)
        return 7;
    return 0;
}
