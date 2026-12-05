#include "rt_event.h"

namespace leanclr
{
namespace platform
{

bool Event::set() noexcept
{
    signaled = true;
    return true;
}

bool Event::reset() noexcept
{
    signaled = false;
    return true;
}

} // namespace platform
} // namespace leanclr
