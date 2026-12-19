#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<vm::RtReflectionMethod*> inflated_constructor(vm::RtReflectionRuntimeType* type, vm::RtReflectionMethod* source) noexcept;
RtResult<vm::RtReflectionMethod*> inflated_method(vm::RtReflectionRuntimeType* type, vm::RtReflectionMethod* source) noexcept;
} // namespace leanclr::icalls
