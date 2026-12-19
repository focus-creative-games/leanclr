#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<bool> file_set_length(intptr_t handle, int64_t length, int32_t* error) noexcept;
RtResult<bool> file_flush(intptr_t handle, int32_t* error) noexcept;
} // namespace leanclr::icalls
