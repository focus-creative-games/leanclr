#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<intptr_t> create_mutex(bool owned, const Utf16Char*, int32_t length, bool* created) noexcept;
RtResult<intptr_t> create_semaphore(int32_t initial, int32_t maximum, const Utf16Char*, int32_t length, int32_t* error) noexcept;
RtResult<bool> release_mutex(intptr_t handle) noexcept;
RtResult<bool> release_semaphore(intptr_t handle, int32_t count, int32_t* previous) noexcept;
} // namespace leanclr::icalls
