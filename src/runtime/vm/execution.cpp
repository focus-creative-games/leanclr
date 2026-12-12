#include "execution.h"

#if defined(LEANCLR_EXECUTION_FULL)
namespace leanclr::vm
{
thread_local bool Execution::owned = false;
thread_local bool Execution::shared = false;
thread_local Execution::Claim Execution::local{};
Execution execution;
} // namespace leanclr::vm
#endif
