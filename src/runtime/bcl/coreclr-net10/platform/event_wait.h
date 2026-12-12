#pragma once
#include <cstdint>

namespace leanclr::platform::event_wait
{
void wake_stopping_workers();
intptr_t create(bool manual_reset, bool signaled);
bool close(intptr_t handle);
bool set(intptr_t handle, bool signaled);
int32_t signal_and_wait(intptr_t signal, intptr_t target, int32_t milliseconds);
int32_t wait(const intptr_t* handles, int32_t count, bool all, int32_t milliseconds);
} // namespace leanclr::platform::event_wait
