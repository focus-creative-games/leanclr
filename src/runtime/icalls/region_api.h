#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<bool> construct_region(vm::RtRegionInfo* region, vm::RtString* name) noexcept;
}
