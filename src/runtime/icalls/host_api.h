#pragma once
#include <cstring>
#include <type_traits>
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
struct DateOffset
{
    uint64_t words[2];
};

RtResult<int64_t> process_data(int32_t process, int32_t query, int32_t* error) noexcept;
RtResult<DateOffset> file_time_offset(const void* address) noexcept;

template <typename T>
inline RtResult<T> file_time_offset_as(const void* address) noexcept
{
    static_assert(sizeof(T) == sizeof(DateOffset) && std::is_trivially_copyable_v<T>);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(DateOffset, value, file_time_offset(address));
    T result;
    std::memcpy(&result, &value, sizeof(result));
    RET_OK(result);
}

RtResult<intptr_t> crypt_oid_info(uint32_t type, intptr_t key, uint32_t group) noexcept;
RtResult<int32_t> network_params(intptr_t address, int32_t* length) noexcept;
RtResult<vm::RtObject*> deflate_create(uint32_t mode, bool gzip, vm::RtObject* target, intptr_t data) noexcept;
RtResult<int32_t> deflate_close(intptr_t stream) noexcept;
RtResult<int32_t> deflate_flush(vm::RtObject* handle) noexcept;
RtResult<int32_t> deflate_read(vm::RtObject* handle, intptr_t buffer, int32_t count) noexcept;
RtResult<int32_t> deflate_write(vm::RtObject* handle, intptr_t buffer, int32_t count) noexcept;
} // namespace leanclr::icalls
