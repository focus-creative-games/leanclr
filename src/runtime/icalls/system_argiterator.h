#pragma once

#include "icall_base.h"

namespace leanclr
{
namespace icalls
{

class SystemArgIterator
{
  public:
    static utils::Span<vm::InternalCallEntry> get_internal_call_entries() noexcept;

    // Setup the ArgIterator
    static RtResultVoid setup(void* /*this_arg*/, intptr_t sig, intptr_t first_arg) noexcept;

    // Get next argument
    static RtResultVoid int_get_next_arg(void* /*this_arg*/, void* value) noexcept;

    // Get next argument with type
    static RtResultVoid int_get_next_arg_with_type(void* /*this_arg*/, void* value, intptr_t rth_handle) noexcept;

    // Get next argument type
    static RtResult<intptr_t> int_get_next_arg_type(void* /*this_arg*/) noexcept;
};

} // namespace icalls
} // namespace leanclr
