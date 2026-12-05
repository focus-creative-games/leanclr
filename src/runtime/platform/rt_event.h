#pragma once

#include "core/rt_base.h"

namespace leanclr
{
namespace platform
{

/// Accessed under the runtime execution lock.
class Event
{
  public:
    Event(bool manual, bool initial) noexcept : manual(manual), signaled(initial)
    {
    }

    bool manual, signaled;
    ~Event() noexcept = default;

    bool set() noexcept;
    bool reset() noexcept;
};

} // namespace platform
} // namespace leanclr
