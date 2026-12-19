#pragma once

#include "icall_base.h"

namespace leanclr
{
namespace icalls
{

class SystemIOPath
{
  public:
    static RtResult<uint32_t> get_temp_path_buffer(int32_t capacity, Utf16Char* buffer) noexcept;
    static utils::Span<vm::InternalCallEntry> get_internal_call_entries() noexcept;

    // System.IO.Path icalls
    static RtResult<vm::RtString*> get_temp_path() noexcept;
};

} // namespace icalls
} // namespace leanclr
