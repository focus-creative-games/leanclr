#include "codegen/leanclr_common.h"
#include "bcl/coreclr-net10/icalls/system_exception.h"
#include "bcl/coreclr-net10/icalls/system_runtimefieldhandle.h"
#include "bcl/coreclr-net10/icalls/system_string.h"

using namespace leanclr;

struct FieldHandle
{
    intptr_t value;
};

int main()
{
    using codegen::invoke_runtime_api;
    auto count = invoke_runtime_api(&icalls::SystemException::get_exception_count);
    if (count.is_err() || count.unwrap() != icalls::SystemException::get_exception_count())
        return 1;
    if (invoke_runtime_api(&icalls::SystemException::prepare_for_foreign_exception_raise).is_err())
        return 2;

    // Reject out-of-range native lengths before truncation or any allocator access.
    auto invalid_length = [](intptr_t length)
    {
        auto result = codegen::invoke_runtime_api(&icalls::SystemString::fast_allocate_string_native, static_cast<void*>(nullptr), length);
        return result.is_err() && result.unwrap_err() == RtErr::ArgumentOutOfRange;
    };
    if (!invalid_length(-1) || !invalid_length(INTPTR_MAX))
        return 3;

    auto get_handle = &icalls::SystemRuntimeFieldHandle::get_static_field_handle<FieldHandle>;
    auto missing = invoke_runtime_api(get_handle, FieldHandle{0}, static_cast<void*>(nullptr));
    if (!missing.is_err() || missing.unwrap_err() != RtErr::ArgumentNull)
        return 4;
    metadata::RtFieldInfo field{};
    FieldHandle input{reinterpret_cast<intptr_t>(&field)};
    auto result = invoke_runtime_api(get_handle, input, static_cast<void*>(nullptr));
    if (result.is_err() || result.unwrap().value != input.value)
        return 5;
    return 0;
}
