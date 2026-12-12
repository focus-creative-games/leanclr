#include "thread_workers.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include "managed_layouts.h"
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/rt_exception.h"
#include "vm/rt_thread.h"
#include "vm/runtime.h"
#include "interp/machine_state.h"
#include "gc/gc_roots.h"
#include <chrono>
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
size_t workers = 0;
bool draining = false;
thread_local bool is_worker = false;

bool has_state(RtInternalThread* thread, RtThreadState flag)
{
    return (static_cast<int>(thread->state) & static_cast<int>(flag)) != 0;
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
    if (result.is_err())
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
    --workers;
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
    if (draining || !has_state(internal, RtThreadState::Unstarted))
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
    ++workers;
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
    if (timeout > 0)
        RET_OK(worker_changed.wait_for(execution, std::chrono::milliseconds(timeout), stopped));
    worker_changed.wait(execution, stopped);
    RET_OK(true);
}

bool Thread::drain_workers()
{
    if (is_worker)
        return false;
    draining = true;
    worker_changed.wait(execution, [] { return workers == 0; });
    return true;
}
} // namespace leanclr::vm
#endif
