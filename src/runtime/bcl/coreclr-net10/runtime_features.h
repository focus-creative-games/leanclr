#pragma once
#include "core/rt_base.h"

namespace leanclr::intrinsics
{
inline RtResult<bool> dynamic_code_available() noexcept
{
    RET_OK(false);
}
} // namespace leanclr::intrinsics

namespace leanclr::icalls
{
inline RtResult<bool> assembly_is_dynamic(intptr_t) noexcept
{
    RET_OK(false);
}
} // namespace leanclr::icalls
