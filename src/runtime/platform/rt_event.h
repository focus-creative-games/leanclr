#pragma once

#include "core/rt_base.h"

namespace leanclr
{
namespace platform
{

/// A portable event for nonblocking waits on the single managed thread.
class Event
{
  public:
    Event(bool manual_reset, bool initial_state) noexcept : _manual_reset(manual_reset), _signaled(initial_state)
    {
    }

    ~Event() noexcept = default;

    bool set() noexcept;
    bool reset() noexcept;
    bool try_wait() noexcept;

  private:
    bool _manual_reset;
    bool _signaled;
};

/// Owns a heap-allocated `Event`; the managed `IntPtr` is a pointer to this wrapper object.
class EventHandle
{
  public:
    explicit EventHandle(Event* ev) noexcept;
    ~EventHandle() noexcept;

    Event& get() noexcept
    {
        return *m_event;
    }

    EventHandle(const EventHandle&) = delete;
    EventHandle& operator=(const EventHandle&) = delete;

  private:
    Event* m_event;
};

} // namespace platform
} // namespace leanclr
