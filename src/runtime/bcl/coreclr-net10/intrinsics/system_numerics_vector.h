#pragma once
#include <cstring>

#include "vm/intrinsics.h"

namespace leanclr
{
namespace intrinsics
{

class SystemNumericsVector
{
  public:
    // Generated AOT structs and interpreter slots have the same 16-byte payload.
    template <typename Result, typename T, typename... Rest>
    static RtResult<Result> create128(T a, Rest... rest) noexcept
    {
        static_assert(sizeof(Result) == 16 && sizeof(T) * (1 + sizeof...(Rest)) == 16);
        T values[] = {a, rest...};
        Result result;
        std::memcpy(&result, values, sizeof(result));
        RET_OK(result);
    }

    static utils::Span<vm::IntrinsicEntry> get_intrinsic_entries() noexcept;

    // Get whether hardware acceleration is supported
    static RtResult<bool> get_is_hardware_accelerated() noexcept;
    static RtResult<int32_t> get_count(const metadata::RtMethodInfo* method, int32_t vector_size) noexcept;
};

} // namespace intrinsics
} // namespace leanclr
