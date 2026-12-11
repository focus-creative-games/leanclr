#include "rt_event.h"

namespace leanclr
{
namespace platform
{

bool Event::set() noexcept
{
    _signaled = true;
    return true;
}

bool Event::reset() noexcept
{
    _signaled = false;
    return true;
}

bool Event::try_wait() noexcept
{
    if (!_signaled)
        return false;
    _signaled = _manual_reset;
    return true;
}

EventHandle::EventHandle(Event* ev) noexcept : m_event(ev)
{
}

EventHandle::~EventHandle() noexcept
{
    delete m_event;
    m_event = nullptr;
}

} // namespace platform
} // namespace leanclr
