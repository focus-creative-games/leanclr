#include "codegen/leanclr_common.h"
#include "bcl/coreclr-net10/icalls/system_exception.h"
#include "bcl/coreclr-net10/icalls/system_runtimefieldhandle.h"
#include "bcl/coreclr-net10/icalls/system_string.h"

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
    const metadata::RtFieldInfo* field_ptr = &field;
    auto opaque = codegen::adapt_runtime_argument<void**>(&field_ptr);
    if (reinterpret_cast<const void*>(opaque) != &field_ptr)
        return 6;
    auto native_handle = codegen::adapt_runtime_result<FieldHandle>(RtResult<const metadata::RtFieldInfo*>::Ok(&field));
    if (native_handle.is_err() || native_handle.unwrap().value != input.value)
        return 7;
    auto missing_handle = codegen::adapt_runtime_result<FieldHandle>(RtResult<intptr_t>::Err(RtErr::ArgumentNull));
    if (missing_handle.is_ok() || missing_handle.unwrap_err() != RtErr::ArgumentNull)
        return 8;
    auto converted = codegen::adapt_runtime_result<ExplicitHandle>(RtResult<intptr_t>::Ok(42));
    if (converted.is_err() || converted.unwrap().value != 43)
        return 9;
    return 0;
}
