#pragma once

#include "codegen/leanclr_common.h"

// Test-only replacement of the lookup at a single generated call site.
static leanclr::RtResult<leanclr::vm::RtReflectionType*> fail_first_lookup(const leanclr::metadata::RtClass* klass)
{
    using namespace leanclr;
    static bool first = true;
    if (first)
    {
        first = false;
        RET_ERR(RtErr::OutOfMemory);
    }
    return vm::Reflection::get_klass_reflection_object(klass);
}
