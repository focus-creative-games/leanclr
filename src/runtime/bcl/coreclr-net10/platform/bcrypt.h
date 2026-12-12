#pragma once

#include "core/rt_base.h"

namespace leanclr
{
namespace platform
{
class Bcrypt
{
  public:
#if defined(LEANCLR_EXECUTION_FULL)
    static uint32_t hash(uintptr_t algorithm, uint8_t* key, int32_t key_size, uint8_t* input, int32_t size, uint8_t* output, int32_t capacity);
#endif
    static uint32_t gen_random(intptr_t algo_handle, uint8_t* buffer, int32_t length, int32_t flags);
};
} // namespace platform
} // namespace leanclr