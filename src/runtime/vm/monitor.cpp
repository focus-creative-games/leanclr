#include "monitor.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include "execution.h"
#include "rt_thread.h"
#include "gc/gc_roots.h"
#include <chrono>
#include <list>
#include <memory>
#include <thread>
#include <unordered_map>
#else
#include "utils/hashmap.h"
#endif

namespace leanclr
{
namespace vm
{

#if defined(LEANCLR_EXECUTION_FULL)
namespace
{
struct Waiter
{
    std::condition_variable_any changed;
    bool signaled = false;
};

struct Contention
{
    std::condition_variable_any available;
    std::list<Waiter*> sleepers;
    size_t waiting = 0;
};

struct Record
{
    std::thread::id owner;
    uint32_t depth = 0;
    std::unique_ptr<Contention> contention;

    Contention& queue()
    {
        if (!contention)
            contention = std::make_unique<Contention>();
        return *contention;
    }
};

std::unordered_map<RtObject*, Record> monitors;
uint64_t contention_count = 0;

template <class Predicate>
bool wait_until(std::condition_variable_any& event, int32_t timeout, Predicate ready)
{
    auto completed = [&] { return ready() || Thread::stopping_worker(); };
    if (timeout < 0)
        event.wait(execution, completed);
    else
        event.wait_for(execution, std::chrono::milliseconds(timeout), completed);
    return ready();
}
} // namespace

void register_monitor_roots()
{
    gc::GcRoots::register_visit_object_roots(
        [](gc::GcVisitObjectRoot visit, void* data)
        {
            for (const auto& entry : monitors)
                visit(entry.first, data);
        });
}

void Monitor::wake_stopping_workers()
{
    for (auto& entry : monitors)
        if (auto& q = entry.second.contention)
        {
            q->available.notify_all();
            for (auto* sleeper : q->sleepers)
                sleeper->changed.notify_one();
        }
}

uint64_t Monitor::get_contention_count()
{
    return contention_count;
}

bool Monitor::monitor_try_enter(RtObject* obj, int32_t timeout)
{
    auto& record = monitors[obj];
    const auto self = std::this_thread::get_id();
    if (record.depth && record.owner != self)
    {
        if (!timeout)
            return false;
        ++contention_count;
        auto& queue = record.queue();
        ++queue.waiting;
        const bool acquired = wait_until(queue.available, timeout, [&] { return !record.depth; });
        --queue.waiting;
        if (!acquired)
            return false;
    }
    record.owner = self;
    ++record.depth;
    return true;
}

void Monitor::enter(RtObject* obj)
{
    monitor_try_enter(obj, -1);
}

bool Monitor::monitor_test_owner(RtObject* obj)
{
    auto it = monitors.find(obj);
    return it != monitors.end() && it->second.depth && it->second.owner == std::this_thread::get_id();
}

bool Monitor::monitor_test_synchronized(RtObject* obj)
{
    auto it = monitors.find(obj);
    return it != monitors.end() && it->second.depth;
}

void Monitor::exit(RtObject* obj)
{
    auto it = monitors.find(obj);
    assert(it != monitors.end() && monitor_test_owner(obj));
    auto& record = it->second;
    if (--record.depth)
        return;
    if (record.contention && record.contention->waiting)
        record.contention->available.notify_one();
    else
        monitors.erase(it);
}

bool Monitor::monitor_wait(RtObject* obj, int32_t timeout)
{
    auto& record = monitors.at(obj);
    assert(monitor_test_owner(obj));
    auto& queue = record.queue();
    Waiter waiter;
    auto pos = queue.sleepers.insert(queue.sleepers.end(), &waiter);
    ++queue.waiting;
    const auto depth = record.depth;
    record.depth = 0;
    queue.available.notify_one();
    bool signaled = wait_until(waiter.changed, timeout, [&] { return waiter.signaled; });
    if (!signaled)
        queue.sleepers.erase(pos);
    if (!wait_until(queue.available, -1, [&] { return !record.depth; }))
    {
        --queue.waiting;
        return false;
    }
    --queue.waiting;
    record.owner = std::this_thread::get_id();
    record.depth = depth;
    return signaled;
}

void Monitor::monitor_pulse(RtObject* obj)
{
    auto& record = monitors.at(obj);
    if (!record.contention || record.contention->sleepers.empty())
        return;
    auto& sleepers = record.contention->sleepers;
    auto* waiter = sleepers.front();
    sleepers.pop_front();
    waiter->signaled = true;
    waiter->changed.notify_one();
}

void Monitor::monitor_pulse_all(RtObject* obj)
{
    auto& record = monitors.at(obj);
    if (record.contention)
        while (!record.contention->sleepers.empty())
            monitor_pulse(obj);
}

void Monitor::monitor_try_enter_with_atomic_var(RtObject* obj, int32_t timeout, bool* taken)
{
    *taken = monitor_try_enter(obj, timeout);
}
#else
static utils::HashMap<RtObject*, int32_t>& get_g_monitor_count()
{
    static utils::HashMap<RtObject*, int32_t> value;
    return value;
}

void Monitor::enter(RtObject* obj)
{
    // FIXME
    get_g_monitor_count()[obj]++;
}

void Monitor::exit(RtObject* obj)
{
    // FIXME
    auto it = get_g_monitor_count().find(obj);
    if (it == get_g_monitor_count().end())
    {
        return;
    }
    it->second--;
    if (it->second == 0)
    {
        get_g_monitor_count().erase(it);
    }
}

bool Monitor::monitor_test_synchronized(RtObject* obj)
{
    // FIXME
    auto it = get_g_monitor_count().find(obj);
    return it != get_g_monitor_count().end();
}

void Monitor::monitor_pulse(RtObject* obj)
{
    // FIXME
}

void Monitor::monitor_pulse_all(RtObject* obj)
{
    // FIXME
}

bool Monitor::monitor_wait(RtObject* obj, int32_t milliseconds_timeout)
{
    // FIXME
    auto it = get_g_monitor_count().find(obj);
    return it != get_g_monitor_count().end();
}

bool Monitor::monitor_try_enter(RtObject* obj, int32_t timeout)
{
    // FIXME
    get_g_monitor_count()[obj]++;
    return true;
}

void Monitor::monitor_try_enter_with_atomic_var(RtObject* obj, int32_t timeout, bool* lock_taken)
{
    // FIXME
    get_g_monitor_count()[obj]++;
    *lock_taken = true;
}

bool Monitor::monitor_test_owner(RtObject* obj)
{
    // FIXME
    auto it = get_g_monitor_count().find(obj);
    return it != get_g_monitor_count().end();
}

#endif
} // namespace vm
} // namespace leanclr
