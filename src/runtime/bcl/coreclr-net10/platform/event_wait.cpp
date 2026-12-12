#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && !defined(LEANCLR_PLATFORM_WIN)
#include "event_wait.h"
#include "platform/rt_sys.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <unordered_map>

namespace leanclr::platform::event_wait
{
namespace
{
constexpr int32_t timeout_result = 258;
struct Wait;

struct Subscription
{
    Wait* waiter;
    Subscription* next;
    Subscription* previous;
};

struct Event
{
    bool manual;
    bool signaled;
    Subscription* first = nullptr;
};

std::mutex mutex;
std::unordered_map<intptr_t, std::shared_ptr<Event>> events;

struct Wait
{
    const std::shared_ptr<Event>* events;
    int32_t count;
    bool all;
    int32_t result = timeout_result;
    std::condition_variable changed;
    Wait* next = nullptr;
    Wait** previous = nullptr;

    bool acquire()
    {
        for (int32_t i = 0; i < count; ++i)
        {
            auto& event = *events[i];
            if (all && !event.signaled)
                return false;
            if (!all && event.signaled)
            {
                event.signaled = event.manual;
                result = i;
                return true;
            }
        }
        if (!all)
            return false;
        for (int32_t i = 0; i < count; ++i)
            events[i]->signaled = events[i]->manual;
        result = 0;
        return true;
    }
};

Wait* parked_workers = nullptr;

bool set_locked(intptr_t handle, bool signaled)
{
    auto it = events.find(handle);
    if (it == events.end())
    {
        RtSys::set_last_win32_error(6);
        return false;
    }
    auto& event = *it->second;
    event.signaled = signaled;
    for (auto* node = event.first; event.signaled && node; node = node->next)
    {
        auto& w = *node->waiter;
        if (w.result == timeout_result && w.acquire())
            w.changed.notify_one();
    }
    return true;
}

template <size_t Capacity>
int32_t wait_for(const intptr_t* handles, int32_t count, bool all, int32_t milliseconds, intptr_t signal = 0)
{
    // Copy the handles while managed storage is still protected by VM admission.
    std::array<intptr_t, Capacity> ids;
    std::copy_n(handles, count, ids.begin());
    vm::NativeWaitScope native(milliseconds != 0);
    std::unique_lock<std::mutex> lock(mutex);
    std::array<std::shared_ptr<Event>, Capacity> retained;
    for (int32_t i = 0; i < count; ++i)
    {
        auto it = events.find(ids[i]);
        if (it == events.end())
        {
            RtSys::set_last_win32_error(6);
            return -1;
        }
        if (all && std::find(ids.begin(), ids.begin() + i, ids[i]) != ids.begin() + i)
        {
            RtSys::set_last_win32_error(87);
            return -1;
        }
        retained[i] = it->second;
    }

    if (signal && !set_locked(signal, true))
        return -1;
    Wait waiter{retained.data(), count, all};
    if (waiter.acquire() || !milliseconds)
        return waiter.result;

    // Link only to the events of this wait. Set commits the acquisition under
    // the mutex, so an immediate Reset cannot retract an already granted wakeup.
    std::array<Subscription, Capacity> nodes;
    for (int32_t i = 0; i < count; ++i)
    {
        auto& first = retained[i]->first;
        nodes[i] = {&waiter, first, nullptr};
        if (first)
            first->previous = &nodes[i];
        first = &nodes[i];
    }
    if (vm::Thread::is_runtime_worker())
    {
        waiter.next = parked_workers;
        waiter.previous = &parked_workers;
        if (waiter.next)
            waiter.next->previous = &waiter.next;
        parked_workers = &waiter;
    }
    auto granted = [&] { return waiter.result != timeout_result || vm::Thread::stopping_worker(); };
    if (milliseconds < 0)
        waiter.changed.wait(lock, granted);
    else
        waiter.changed.wait_for(lock, std::chrono::milliseconds(milliseconds), granted);
    if (waiter.previous)
    {
        *waiter.previous = waiter.next;
        if (waiter.next)
            waiter.next->previous = waiter.previous;
    }
    for (int32_t i = 0; i < count; ++i)
    {
        const auto& node = nodes[i];
        if (node.next)
            node.next->previous = node.previous;
        if (node.previous)
            node.previous->next = node.next;
        else
            retained[i]->first = node.next;
    }
    return waiter.result;
}
} // namespace

void wake_stopping_workers()
{
    std::lock_guard<std::mutex> lock(mutex);
    for (auto* w = parked_workers; w; w = w->next)
        w->changed.notify_one();
}

intptr_t create(bool manual_reset, bool signaled)
{
    auto event = std::make_shared<Event>(Event{manual_reset, signaled});
    auto handle = reinterpret_cast<intptr_t>(event.get());
    std::lock_guard<std::mutex> lock(mutex);
    events.emplace(handle, std::move(event));
    RtSys::set_last_win32_error(0);
    return handle;
}

bool close(intptr_t handle)
{
    std::lock_guard<std::mutex> lock(mutex);
    return events.erase(handle) != 0;
}

bool set(intptr_t handle, bool signaled)
{
    std::lock_guard<std::mutex> lock(mutex);
    return set_locked(handle, signaled);
}

int32_t signal_and_wait(intptr_t signal, intptr_t target, int32_t milliseconds)
{
    if (!signal || milliseconds < -1)
    {
        RtSys::set_last_win32_error(!signal ? 6 : 87);
        return -1;
    }
    return wait_for<1>(&target, 1, false, milliseconds, signal);
}

int32_t wait(const intptr_t* handles, int32_t count, bool all, int32_t milliseconds)
{
    if (!handles || count <= 0 || count > 64 || milliseconds < -1)
    {
        RtSys::set_last_win32_error(87);
        return -1;
    }
    if (count == 1)
        return wait_for<1>(handles, count, all, milliseconds);
    return wait_for<64>(handles, count, all, milliseconds);
}
} // namespace leanclr::platform::event_wait
#endif
