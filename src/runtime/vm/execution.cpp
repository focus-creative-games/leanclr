#include "execution.h"

#if defined(LEANCLR_EXECUTION_FULL)
namespace leanclr::vm
{
thread_local bool Execution::owned = false;
Execution execution;
} // namespace leanclr::vm
#endif
