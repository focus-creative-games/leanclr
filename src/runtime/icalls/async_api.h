#pragma once
#include "icall_base.h"

namespace leanclr::icalls
{
RtResult<vm::RtObject*> invoke_async_result(vm::RtObject* result) noexcept;
RtResult<bool> supports_btls() noexcept;
} // namespace leanclr::icalls
