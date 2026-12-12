#include "thread_workers.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include "managed_layouts.h"
#include "platform/event_wait.h"
#include "platform/completion_port.h"
#include "vm/monitor.h"
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/rt_exception.h"
#include "vm/rt_thread.h"
#include "vm/runtime.h"
#include "interp/machine_state.h"
#include "gc/gc_roots.h"
#include <chrono>
#include <vector>
#include <algorithm>
#include <condition_variable>
#if defined(_WIN32)
#include <process.h>
#else
#include <pthread.h>
#endif

namespace leanclr::vm
{
namespace
{
std::condition_variable_any worker_changed;
std::vector<RtInternalThread*> workers;
std::atomic<bool> stopping_workers{false};
bool draining = false;
thread_local bool is_worker = false;
thread_local bool host_attached = false;
thread_local bool host_entered = false;
size_t attached_hosts = 0;

bool has_state(RtInternalThread* thread, RtThreadState flag)
{
    return (static_cast<int>(thread->state) & static_cast<int>(flag)) != 0;
}

template <class Predicate>
RtResult<bool> wait_interruptibly(int32_t timeout, Predicate ready)
{
    auto* current = Thread::get_current_thread();
    auto native = [&] { return reinterpret_cast<RtInternalThread*>(current->native_thread); };
    auto interrupted = [&] { return native() && native()->thread_interrupt_requested; };
    auto complete = [&] { return Thread::stopping_worker() || interrupted() || ready(); };
    if (auto* thread = native())
        thread->state = static_cast<RtThreadState>(static_cast<int>(thread->state) | static_cast<int>(RtThreadState::WaitSleepJoin));
    if (timeout == -1)
        worker_changed.wait(execution, complete);
    else
        worker_changed.wait_for(execution, std::chrono::milliseconds(timeout), complete);
    if (auto* thread = native())
        Thread::clear_state(thread, RtThreadState::WaitSleepJoin);
    if (Thread::stopping_worker())
        return RtErr::RuntimeShutdown;
    if (interrupted())
    {
        native()->thread_interrupt_requested = false;
        return RtErr::ThreadInterrupted;
    }
    RET_OK(ready());
}

void run_worker(void* arg)
{
    ManagedExecutionScope execution_scope;
    auto* internal = static_cast<RtInternalThread*>(arg);
    auto* thread = static_cast<RtThread*>(internal->coreclr_managed_thread);
    interp::MachineState::initialize();
    is_worker = true;
    Thread::attach_managed_thread(thread);
    auto* callback = internal->handle->start_callback;
    auto result = Runtime::invoke_object_arguments_without_run_cctor(callback, thread, nullptr, 0);
    if (result.is_err() && !Thread::stopping_worker())
    {
        auto* ex = Exception::get_current_exception();
        if (!ex)
            ex = Exception::raise_error_as_exception(result.unwrap_err(), nullptr, nullptr);
        Exception::report_unhandled_exception(ex);
    }
    thread->is_dead = true;
    Thread::set_state(internal, RtThreadState::Stopped);
    Thread::detach(thread);
    gc::GcRoots::unregister_slot(&internal->coreclr_managed_thread);
    interp::MachineState::get_global_machine_state().release_thread();
    workers.erase(std::find(workers.begin(), workers.end(), internal));
    worker_changed.notify_all();
}

bool launch(RtInternalThread* internal, int32_t stack_size)
{
#if defined(_WIN32)
    return _beginthread(run_worker, static_cast<unsigned>(stack_size), internal) != static_cast<uintptr_t>(-1);
#else
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0)
        return false;
    pthread_t id;
    bool ok = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0 &&
              (stack_size == 0 || pthread_attr_setstacksize(&attr, std::max<size_t>(stack_size, PTHREAD_STACK_MIN)) == 0) &&
              pthread_create(
                  &id, &attr,
                  [](void* data) -> void*
                  {
                      run_worker(data);
                      return nullptr;
                  },
                  internal) == 0;
    pthread_attr_destroy(&attr);
    return ok;
#endif
}
} // namespace

RtResultVoid start_coreclr_worker(RtInternalThread* internal, int32_t stack_size)
{
    if (!internal || !internal->coreclr_managed_thread)
        return RtErr::ArgumentNull;
    if (stack_size < 0)
        return RtErr::ArgumentOutOfRange;
    if (stopping_workers.load(std::memory_order_relaxed) || !has_state(internal, RtThreadState::Unstarted))
        return RtErr::ThreadState;
    internal->handle->start_callback = Class::get_method_for_name(internal->coreclr_managed_thread->klass, "StartCallback", 0, false);
    if (!internal->handle->start_callback)
        return RtErr::MissingMethod;
    gc::GcRoots::register_slot(&internal->coreclr_managed_thread);
    if (!launch(internal, stack_size))
    {
        gc::GcRoots::unregister_slot(&internal->coreclr_managed_thread);
        return RtErr::OutOfMemory;
    }
    workers.push_back(internal);
    Thread::clear_state(internal, RtThreadState::Unstarted);
    RET_VOID_OK();
}

RtResult<bool> join_coreclr_thread(RtInternalThread* internal, int32_t timeout)
{
    if (!internal)
        return RtErr::ArgumentNull;
    if (timeout < -1)
        return RtErr::ArgumentOutOfRange;
    if (has_state(internal, RtThreadState::Unstarted))
        return RtErr::ThreadState;
    auto stopped = [&] { return has_state(internal, RtThreadState::Stopped); };
    if (timeout == 0)
        RET_OK(stopped());
    if (stopped())
        RET_OK(true);
    return wait_interruptibly(timeout, stopped);
}

RtResultVoid sleep_coreclr_thread(int32_t timeout)
{
    if (timeout < -1)
        return RtErr::ArgumentOutOfRange;
    RET_ERR_ON_FAIL(wait_interruptibly(timeout, [] { return false; }));
    RET_VOID_OK();
}

RtResultVoid interrupt_coreclr_thread(RtInternalThread* internal)
{
    if (!internal)
        return RtErr::ArgumentNull;
    internal->thread_interrupt_requested = true;
    worker_changed.notify_all();
    RET_VOID_OK();
}

bool Thread::attach_host()
{
    if (host_attached)
        return host_entered && Execution::owned;
    if (is_worker || Execution::owned)
        return false;
    execution.lock();
    if (draining || Runtime::get_state() != Runtime::State::Running)
    {
        execution.unlock();
        return false;
    }
    if (!has_current_thread())
    {
        interp::MachineState::initialize();
        if (!attach_current_thread(nullptr))
        {
            interp::MachineState::get_global_machine_state().release_thread();
            execution.unlock();
            return false;
        }
    }
    ++attached_hosts;
    host_attached = host_entered = true;
    return true;
}

bool Thread::leave_host_execution()
{
    if (!host_entered || !Execution::owned || interp::MachineState::get_global_machine_state().has_active_frames())
        return false;
    host_entered = false;
    execution.unlock();
    return true;
}

bool Thread::enter_host_execution()
{
    if (!host_attached || host_entered || Execution::owned)
        return false;
    execution.lock();
    host_entered = true;
    return true;
}

bool Thread::detach_host()
{
    if (!host_entered || !Execution::owned || interp::MachineState::get_global_machine_state().has_active_frames())
        return false;
    auto* thread = get_current_thread();
    if (thread != get_main_thread())
    {
        thread->is_dead = true;
        if (auto* internal = reinterpret_cast<RtInternalThread*>(thread->native_thread))
            set_state(internal, RtThreadState::Stopped);
        detach(thread);
        interp::MachineState::get_global_machine_state().release_thread();
    }
    --attached_hosts;
    host_attached = host_entered = false;
    worker_changed.notify_all();
    execution.unlock();
    return true;
}

bool Thread::is_runtime_worker()
{
    return is_worker;
}

bool Thread::stopping_worker()
{
    return stopping_workers.load(std::memory_order_relaxed) && is_worker;
}

void Thread::notify_worker_state_change()
{
    if (draining)
        worker_changed.notify_all();
}

bool Thread::drain_workers()
{
    if (is_worker || host_attached)
        return false;
    draining = true;
    worker_changed.wait(
        execution,
        [] { return !attached_hosts && std::all_of(workers.begin(), workers.end(), [](auto* t) { return has_state(t, RtThreadState::Background); }); });
    stopping_workers.store(true, std::memory_order_relaxed);
    execution.request_terminal_poll();
    Monitor::wake_stopping_workers();
#if !defined(LEANCLR_PLATFORM_WIN)
    platform::event_wait::wake_stopping_workers();
    platform::completion_port::wake_stopping_workers();
#endif
    worker_changed.notify_all();
    worker_changed.wait(execution, [] { return workers.empty(); });
    return true;
}
} // namespace leanclr::vm
#endif
