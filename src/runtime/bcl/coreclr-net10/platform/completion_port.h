#pragma once
#include <cstdint>

namespace leanclr::platform::completion_port
{
bool close(intptr_t port);
void wake_stopping_workers();
} // namespace leanclr::platform::completion_port
