#include "bcl/coreclr-net10/managed_layouts.h"
#include "system_threading_monitor.h"
#include "icall_base.h"
#include "vm/monitor.h"

namespace leanclr
{
namespace icalls
{

RtResultVoid SystemThreadingMonitor::enter(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
#endif
    vm::Monitor::enter(monitor);
    RET_VOID_OK();
}

/// @icall: System.Threading.Monitor::Enter
static RtResultVoid enter_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                  interp::RtStackObject*) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    return SystemThreadingMonitor::enter(monitor);
}

RtResultVoid SystemThreadingMonitor::exit(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!vm::Monitor::monitor_test_owner(monitor))
        return RtErr::SynchronizationLock;
#endif
    vm::Monitor::exit(monitor);
    RET_VOID_OK();
}

/// @icall: System.Threading.Monitor::Exit
static RtResultVoid exit_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                 interp::RtStackObject*) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    return SystemThreadingMonitor::exit(monitor);
}

RtResult<bool> SystemThreadingMonitor::monitor_test_synchronized(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
#endif
    RET_OK(vm::Monitor::monitor_test_synchronized(monitor));
}

/// @icall: System.Threading.Monitor::Monitor_test_synchronised
static RtResultVoid monitor_test_synchronized_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                      interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingMonitor::monitor_test_synchronized(monitor));
    EvalStackOp::set_return(ret, (int32_t)result);
    RET_VOID_OK();
}

RtResultVoid SystemThreadingMonitor::monitor_pulse(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!vm::Monitor::monitor_test_owner(monitor))
        return RtErr::SynchronizationLock;
#endif
    vm::Monitor::monitor_pulse(monitor);
    RET_VOID_OK();
}

/// @icall: System.Threading.Monitor::Monitor_pulse
static RtResultVoid monitor_pulse_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                          interp::RtStackObject*) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    return SystemThreadingMonitor::monitor_pulse(monitor);
}

RtResultVoid SystemThreadingMonitor::monitor_pulse_all(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!vm::Monitor::monitor_test_owner(monitor))
        return RtErr::SynchronizationLock;
#endif
    vm::Monitor::monitor_pulse_all(monitor);
    RET_VOID_OK();
}

/// @icall: System.Threading.Monitor::Monitor_pulse_all
static RtResultVoid monitor_pulse_all_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                              interp::RtStackObject*) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    return SystemThreadingMonitor::monitor_pulse_all(monitor);
}

RtResult<bool> SystemThreadingMonitor::monitor_wait(vm::RtObject* monitor, int32_t milliseconds_timeout) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!vm::Monitor::monitor_test_owner(monitor))
        return RtErr::SynchronizationLock;
    if (milliseconds_timeout < -1)
        return RtErr::ArgumentOutOfRange;
#endif
    RET_OK(vm::Monitor::monitor_wait(monitor, milliseconds_timeout));
}

/// @icall: System.Threading.Monitor::Monitor_wait
static RtResultVoid monitor_wait_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                         interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    auto milliseconds_timeout = EvalStackOp::get_param<int32_t>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingMonitor::monitor_wait(monitor, milliseconds_timeout));
    EvalStackOp::set_return(ret, (int32_t)result);
    RET_VOID_OK();
}

RtResultVoid SystemThreadingMonitor::monitor_try_enter_with_atomic_var(vm::RtObject* monitor, int32_t timeout, bool* lock_taken) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!lock_taken)
        return RtErr::ArgumentNull;
    if (*lock_taken)
        return RtErr::Argument;
    if (timeout < -1)
        return RtErr::ArgumentOutOfRange;
#endif
    vm::Monitor::monitor_try_enter_with_atomic_var(monitor, timeout, lock_taken);
    RET_VOID_OK();
}

/// @icall: System.Threading.Monitor::try_enter_with_atomic_var
static RtResultVoid monitor_try_enter_with_atomic_var_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*,
                                                              const interp::RtStackObject* params, interp::RtStackObject*) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    auto timeout = EvalStackOp::get_param<int32_t>(params, 1);
    auto lock_taken = EvalStackOp::get_param<bool*>(params, 2);
    return SystemThreadingMonitor::monitor_try_enter_with_atomic_var(monitor, timeout, lock_taken);
}

RtResult<bool> SystemThreadingMonitor::monitor_test_owner(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
#endif
    RET_OK(vm::Monitor::monitor_test_owner(monitor));
}

/// @icall: System.Threading.Monitor::Monitor_test_owner
static RtResultVoid monitor_test_owner_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                               interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingMonitor::monitor_test_owner(monitor));
    EvalStackOp::set_return(ret, (int32_t)result);
    RET_VOID_OK();
}

RtResult<bool> SystemThreadingMonitor::try_enter_fast_path(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
#endif
    RET_OK(vm::Monitor::monitor_try_enter(monitor, 0));
}

/// @icall: System.Threading.Monitor::TryEnter_FastPath
static RtResultVoid try_enter_fast_path_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingMonitor::try_enter_fast_path(monitor));
    EvalStackOp::set_return(ret, (int32_t)result);
    RET_VOID_OK();
}

RtResult<int32_t> SystemThreadingMonitor::try_enter_fast_path_with_timeout(vm::RtObject* monitor, int32_t timeout) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
#endif
    const int32_t enter_helper_result_contention = 0;
    const int32_t enter_helper_result_entered = 1;
#if defined(LEANCLR_EXECUTION_FULL)
    if (timeout < -1)
        return RtErr::ArgumentOutOfRange;
    if (vm::Monitor::monitor_try_enter(monitor, 0))
        RET_OK(enter_helper_result_entered);
    RET_OK(timeout == 0 ? enter_helper_result_contention : 2);
#else
    RET_OK(vm::Monitor::monitor_try_enter(monitor, timeout) ? enter_helper_result_entered : enter_helper_result_contention);
#endif
}

/// @icall: System.Threading.Monitor::TryEnter_FastPath_WithTimeout
static RtResultVoid try_enter_fast_path_with_timeout_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*,
                                                             const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    auto timeout = EvalStackOp::get_param<int32_t>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(int32_t, result, SystemThreadingMonitor::try_enter_fast_path_with_timeout(monitor, timeout));
    EvalStackOp::set_return(ret, result);
    RET_VOID_OK();
}

RtResult<int32_t> SystemThreadingMonitor::exit_fast_path(vm::RtObject* monitor) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (!monitor)
        return RtErr::ArgumentNull;
    if (!vm::Monitor::monitor_test_owner(monitor))
        return RtErr::SynchronizationLock;
#endif
    const int32_t leave_helper_action_none = 0;
    vm::Monitor::exit(monitor);
    RET_OK(leave_helper_action_none);
}

/// @icall: System.Threading.Monitor::Exit_FastPath
static RtResultVoid exit_fast_path_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                           interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(int32_t, result, SystemThreadingMonitor::exit_fast_path(monitor));
    EvalStackOp::set_return(ret, result);
    RET_VOID_OK();
}

RtResult<bool> SystemThreadingMonitor::is_entered_native(vm::RtObject* monitor) noexcept
{
    return monitor_test_owner(monitor);
}

/// @icall: System.Threading.Monitor::IsEnteredNative
static RtResultVoid is_entered_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                              interp::RtStackObject* ret) noexcept
{
    auto monitor = EvalStackOp::get_param<vm::RtObject*>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingMonitor::is_entered_native(monitor));
    EvalStackOp::set_return(ret, (int32_t)result);
    RET_VOID_OK();
}

static vm::InternalCallEntry s_internal_call_entries_system_threading_monitor[] = {
    {"System.Threading.Monitor::Enter(System.Object)", (vm::InternalCallFunction)&SystemThreadingMonitor::enter, enter_invoker},
    {"System.Threading.Monitor::Exit(System.Object)", (vm::InternalCallFunction)&SystemThreadingMonitor::exit, exit_invoker},
    {"System.Threading.Monitor::Monitor_test_synchronised", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_test_synchronized,
     monitor_test_synchronized_invoker},
    {"System.Threading.Monitor::Monitor_pulse", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_pulse, monitor_pulse_invoker},
    {"System.Threading.Monitor::Monitor_pulse_all", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_pulse_all, monitor_pulse_all_invoker},
    {"System.Threading.Monitor::Monitor_wait", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_wait, monitor_wait_invoker},
    {"System.Threading.Monitor::try_enter_with_atomic_var", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_try_enter_with_atomic_var,
     monitor_try_enter_with_atomic_var_invoker},
    {"System.Threading.Monitor::Monitor_test_owner", (vm::InternalCallFunction)&SystemThreadingMonitor::monitor_test_owner, monitor_test_owner_invoker},
    {"System.Threading.Monitor::TryEnter_FastPath", (vm::InternalCallFunction)&SystemThreadingMonitor::try_enter_fast_path, try_enter_fast_path_invoker},
    {"System.Threading.Monitor::TryEnter_FastPath(System.Object)", (vm::InternalCallFunction)&SystemThreadingMonitor::try_enter_fast_path,
     try_enter_fast_path_invoker},
    {"System.Threading.Monitor::TryEnter_FastPath_WithTimeout", (vm::InternalCallFunction)&SystemThreadingMonitor::try_enter_fast_path_with_timeout,
     try_enter_fast_path_with_timeout_invoker},
    {"System.Threading.Monitor::TryEnter_FastPath_WithTimeout(System.Object,System.Int32)",
     (vm::InternalCallFunction)&SystemThreadingMonitor::try_enter_fast_path_with_timeout, try_enter_fast_path_with_timeout_invoker},
    {"System.Threading.Monitor::Exit_FastPath", (vm::InternalCallFunction)&SystemThreadingMonitor::exit_fast_path, exit_fast_path_invoker},
    {"System.Threading.Monitor::Exit_FastPath(System.Object)", (vm::InternalCallFunction)&SystemThreadingMonitor::exit_fast_path, exit_fast_path_invoker},
    {"System.Threading.Monitor::IsEnteredNative", (vm::InternalCallFunction)&SystemThreadingMonitor::is_entered_native, is_entered_native_invoker},
    {"System.Threading.Monitor::IsEnteredNative(System.Object)", (vm::InternalCallFunction)&SystemThreadingMonitor::is_entered_native,
     is_entered_native_invoker},
};

utils::Span<vm::InternalCallEntry> SystemThreadingMonitor::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_threading_monitor,
                                              sizeof(s_internal_call_entries_system_threading_monitor) / sizeof(vm::InternalCallEntry));
}

} // namespace icalls
} // namespace leanclr
