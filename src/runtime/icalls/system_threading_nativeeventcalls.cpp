#include "sync_api.h"
#include "typed_icall.h"
#include <iterator>
#include "bcl/mono/managed_layouts.h"
#include "system_threading_nativeeventcalls.h"

#include "platform/rt_event.h"
#include "vm/execution.h"
#include <chrono>

namespace leanclr
{
namespace icalls
{
struct WaitObject : platform::Event
{
    using platform::Event::Event;

    enum Kind
    {
        EventKind,
        Mutex,
        Semaphore
    } kind = EventKind;

    vm::ThreadContext* owner = nullptr;
    int count = 0, maximum = 0;
    bool abandoned = false;

    bool ready() const
    {
        if (kind == Mutex)
            return !owner || owner == &vm::context;
        return kind == Semaphore ? count > 0 : signaled;
    }

    bool take()
    {
        if (kind == Semaphore)
            --count;
        else if (kind == Mutex)
        {
            owner = &vm::context;
            ++count;
            if (abandoned)
            {
                abandoned = false;
                return true;
            }
        }
        else if (!manual)
            reset();
        return false;
    }

    bool release(int n = 1)
    {
        if (kind == Semaphore)
        {
            if (n <= 0 || n > maximum - count)
                return false;
            count += n;
        }
        else if (kind == Mutex)
        {
            if (owner != &vm::context)
                return false;
            if (!--count)
                owner = nullptr;
        }
        else
            set();
        return true;
    }
};

static std::unordered_map<intptr_t, WaitObject> events;
static intptr_t next_event = 1;
static std::condition_variable_any changed;

RtResult<int32_t> SystemThreadingNativeEventCalls::wait_events(intptr_t* handles, int32_t count, bool all, int32_t timeout) noexcept
{
    if (!handles || count <= 0 || count > 64 || timeout < -1)
        RET_ERR(RtErr::Argument);
    intptr_t ids[64];
    for (int i = 0; i < count; i++)
    {
        ids[i] = handles[i];
        if (all)
            for (int j = 0; j < i; j++)
                if (ids[i] == ids[j])
                    RET_ERR(RtErr::Argument);
    }
    const bool scheduler = vm::timer_scheduler && vm::context.thread == vm::timer_scheduler;
    if (scheduler)
    {
        vm::timer_wait = true;
        vm::service_changed.notify_all();
    }
    int result = 258;
    auto ready = [&]
    {
        if (scheduler && vm::services_stopping)
            return true;
        int first = -1;
        bool complete = true;
        for (int i = 0; i < count; i++)
        {
            auto it = events.find(ids[i]);
            if (it == events.end())
            {
                result = -1;
                return true;
            }
            if (it->second.ready())
            {
                if (first < 0)
                    first = i;
            }
            else
                complete = false;
        }
        if (first < 0 || (all && !complete))
            return false;
        result = all ? 0 : first;
        for (int i = 0; i < count; i++)
            if (all || i == first)
            {
                auto& e = events.at(ids[i]);
                if (e.take() && result < 128)
                    result = 128 + (all ? 0 : i);
            }
        return true;
    };
    if (timeout == -1)
        changed.wait(vm::execution, ready);
    else
        changed.wait_for(vm::execution, std::chrono::milliseconds(timeout), ready);
    if (scheduler)
    {
        vm::timer_wait = false;
        if (vm::services_stopping)
            RET_ERR(RtErr::NotSupported);
    }
    if (result < 0)
        RET_ERR(RtErr::NotSupported);
    RET_OK(result);
}

RtResult<int32_t> SystemThreadingNativeEventCalls::signal_wait(intptr_t signal, intptr_t wait, int32_t timeout) noexcept
{
    if (!events.count(signal) || !events.count(wait))
        RET_ERR(RtErr::NotSupported);
    if (!events.at(signal).release())
        RET_ERR(RtErr::InvalidOperation);
    changed.notify_all();
    return SystemThreadingNativeEventCalls::wait_events(&wait, 1, false, timeout);
}

static RtResultVoid wait_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                 interp::RtStackObject* ret) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(
        int32_t, r,
        SystemThreadingNativeEventCalls::wait_events(EvalStackOp::get_param<intptr_t*>(p, 0), EvalStackOp::get_param<int32_t>(p, 1),
                                                     EvalStackOp::get_param<bool>(p, 2), EvalStackOp::get_param<int32_t>(p, 3)));
    EvalStackOp::set_return(ret, r);
    RET_VOID_OK();
}

static RtResultVoid signal_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                   interp::RtStackObject* ret) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(int32_t, r,
                                            SystemThreadingNativeEventCalls::signal_wait(EvalStackOp::get_param<intptr_t>(p, 0),
                                                                                         EvalStackOp::get_param<intptr_t>(p, 1),
                                                                                         EvalStackOp::get_param<int32_t>(p, 2)));
    EvalStackOp::set_return(ret, r);
    RET_VOID_OK();
}

RtResult<intptr_t> SystemThreadingNativeEventCalls::create_event_icall(bool manual, bool initial, const Utf16Char* name, int32_t name_length,
                                                                       int32_t* error_code) noexcept
{
    if (error_code == nullptr)
    {
        RET_ERR(RtErr::ArgumentNull);
    }
    *error_code = 0;
    // Only process-local unnamed events are supported.
    if (name != nullptr && name_length > 0)
    {
        RET_ERR(RtErr::NotSupported);
    }

    if (next_event == INTPTR_MAX)
        RET_ERR(RtErr::OutOfMemory);
    auto id = next_event++;
    events.try_emplace(id, manual, initial);
    RET_OK(id);
}

RtResult<bool> SystemThreadingNativeEventCalls::set_event_internal(intptr_t handle) noexcept
{
    if (handle == 0)
    {
        RET_OK(false);
    }
    auto it = events.find(handle);
    if (it == events.end() || it->second.kind != WaitObject::EventKind)
        RET_OK(false);
    it->second.set();
    changed.notify_all();
    RET_OK(true);
}

RtResult<bool> SystemThreadingNativeEventCalls::reset_event_internal(intptr_t handle) noexcept
{
    if (handle == 0)
    {
        RET_OK(false);
    }
    auto it = events.find(handle);
    if (it == events.end() || it->second.kind != WaitObject::EventKind)
        RET_OK(false);
    it->second.reset();
    RET_OK(true);
}

RtResultVoid SystemThreadingNativeEventCalls::close_event_internal(intptr_t handle) noexcept
{
    if (handle == 0)
    {
        RET_VOID_OK();
    }
    events.erase(handle);
    changed.notify_all();
    RET_VOID_OK();
}

static RtResultVoid create_event_icall_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                               interp::RtStackObject* ret) noexcept
{
    const bool manual = EvalStackOp::get_param<bool>(params, 0);
    const bool initial = EvalStackOp::get_param<bool>(params, 1);
    const auto* name = EvalStackOp::get_param<const Utf16Char*>(params, 2);
    const int32_t name_length = EvalStackOp::get_param<int32_t>(params, 3);
    int32_t* error_code = EvalStackOp::get_param<int32_t*>(params, 4);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(intptr_t, ip, SystemThreadingNativeEventCalls::create_event_icall(manual, initial, name, name_length, error_code));
    EvalStackOp::set_return(ret, ip);
    RET_VOID_OK();
}

static RtResultVoid set_event_internal_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                               interp::RtStackObject* ret) noexcept
{
    const intptr_t handle = EvalStackOp::get_param<intptr_t>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, ok, SystemThreadingNativeEventCalls::set_event_internal(handle));
    EvalStackOp::set_return(ret, static_cast<int32_t>(ok));
    RET_VOID_OK();
}

static RtResultVoid reset_event_internal_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                 interp::RtStackObject* ret) noexcept
{
    const intptr_t handle = EvalStackOp::get_param<intptr_t>(params, 0);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, ok, SystemThreadingNativeEventCalls::reset_event_internal(handle));
    EvalStackOp::set_return(ret, static_cast<int32_t>(ok));
    RET_VOID_OK();
}

static RtResultVoid close_event_internal_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                 interp::RtStackObject* /*ret*/) noexcept
{
    const intptr_t handle = EvalStackOp::get_param<intptr_t>(params, 0);
    RET_ERR_ON_FAIL(SystemThreadingNativeEventCalls::close_event_internal(handle));
    RET_VOID_OK();
}

RtResult<intptr_t> create_mutex(bool owned, const Utf16Char*, int32_t length, bool* created) noexcept
{
    if (!created)
        RET_ERR(RtErr::NullReference);
    if (length > 0)
        RET_ERR(RtErr::NotSupported);
    if (next_event == INTPTR_MAX)
        RET_ERR(RtErr::OutOfMemory);
    auto id = next_event++;
    auto& e = events.try_emplace(id, false, false).first->second;
    e.kind = WaitObject::Mutex;
    if (owned)
        e.take();
    *created = true;
    RET_OK(id);
}

RtResult<intptr_t> create_semaphore(int32_t initial, int32_t maximum, const Utf16Char*, int32_t length, int32_t* error) noexcept
{
    if (!error)
        RET_ERR(RtErr::NullReference);
    if (length > 0)
        RET_ERR(RtErr::NotSupported);
    if (next_event == INTPTR_MAX)
        RET_ERR(RtErr::OutOfMemory);
    if (initial < 0 || maximum <= 0 || initial > maximum)
        RET_ERR(RtErr::Argument);
    auto id = next_event++;
    auto& e = events.try_emplace(id, false, false).first->second;
    e.kind = WaitObject::Semaphore;
    e.count = initial;
    e.maximum = maximum;
    *error = 0;
    RET_OK(id);
}

RtResult<bool> release_mutex(intptr_t handle) noexcept
{
    auto it = events.find(handle);
    if (it == events.end() || it->second.kind != WaitObject::Mutex || !it->second.release(1))
        RET_OK(false);
    changed.notify_all();
    RET_OK(true);
}

RtResult<bool> release_semaphore(intptr_t handle, int32_t count, int32_t* previous) noexcept
{
    if (!previous)
        RET_ERR(RtErr::NullReference);
    auto it = events.find(handle);
    if (it == events.end() || it->second.kind != WaitObject::Semaphore)
        RET_OK(false);
    *previous = it->second.count;
    if (!it->second.release(count))
        RET_OK(false);
    changed.notify_all();
    RET_OK(true);
}

utils::Span<vm::InternalCallEntry> SystemThreadingNativeEventCalls::get_internal_call_entries() noexcept
{
    static vm::InternalCallEntry s_entries[] = {
        {"System.Threading.Mutex::CreateMutex_icall", (vm::InternalCallFunction)&create_mutex, TypedICall<create_mutex>::run},
        {"System.Threading.Mutex::ReleaseMutex_internal", (vm::InternalCallFunction)&release_mutex, TypedICall<release_mutex>::run},
        {"System.Threading.Semaphore::CreateSemaphore_icall", (vm::InternalCallFunction)&create_semaphore, TypedICall<create_semaphore>::run},
        {"System.Threading.Semaphore::ReleaseSemaphore_internal", (vm::InternalCallFunction)&release_semaphore, TypedICall<release_semaphore>::run},
        {"System.Threading.WaitHandle::Wait_internal", (vm::InternalCallFunction)&wait_events, wait_invoker},
        {"System.Threading.WaitHandle::SignalAndWait_Internal", (vm::InternalCallFunction)&signal_wait, signal_invoker},
        {"System.Threading.NativeEventCalls::CreateEvent_icall(System.Boolean,System.Boolean,System.Char*,System.Int32,System.Int32&)",
         (vm::InternalCallFunction)&SystemThreadingNativeEventCalls::create_event_icall, create_event_icall_invoker},
        {"System.Threading.NativeEventCalls::SetEvent_internal(System.IntPtr)", (vm::InternalCallFunction)&SystemThreadingNativeEventCalls::set_event_internal,
         set_event_internal_invoker},
        {"System.Threading.NativeEventCalls::ResetEvent_internal(System.IntPtr)",
         (vm::InternalCallFunction)&SystemThreadingNativeEventCalls::reset_event_internal, reset_event_internal_invoker},
        {"System.Threading.NativeEventCalls::CloseEvent_internal(System.IntPtr)",
         (vm::InternalCallFunction)&SystemThreadingNativeEventCalls::close_event_internal, close_event_internal_invoker},
    };
    return utils::Span<vm::InternalCallEntry>(s_entries, std::size(s_entries));
}

} // namespace icalls

void vm::abandon_mutexes()
{
    for (auto& item : icalls::events)
    {
        auto& e = item.second;
        if (e.owner == &context)
        {
            e.owner = nullptr;
            e.count = 0;
            e.abandoned = true;
            icalls::changed.notify_all();
        }
    }
}

void vm::wake_event_waiters()
{
    icalls::changed.notify_all();
}
} // namespace leanclr
