#pragma once
#include "vm/rt_managed_types.h"

#if defined(LEANCLR_EXECUTION_FULL)
namespace leanclr::vm
{
RtResultVoid sleep_coreclr_thread(int32_t timeout);
RtResultVoid interrupt_coreclr_thread(RtInternalThread* internal);
RtResultVoid start_coreclr_worker(RtInternalThread* internal, int32_t stack_size);
RtResult<bool> join_coreclr_thread(RtInternalThread* internal, int32_t timeout);
} // namespace leanclr::vm
#endif
