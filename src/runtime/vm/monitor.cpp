#include "monitor.h"
#include "execution.h"
#include "gc/gc_roots.h"
#include <unordered_map>
#include <list>
#include <chrono>

namespace leanclr::vm
{
namespace
{
struct Record
{
    ThreadContext* owner = nullptr;
    unsigned depth = 0, contenders = 0;
    std::list<bool> sleepers;
};

std::unordered_map<RtObject*, Record> locks;
std::condition_variable_any changed;

template <class F>
bool wait_until(int ms, F predicate)
{
    if (ms < 0)
    {
        changed.wait(execution, predicate);
        return true;
    }
    return changed.wait_for(execution, std::chrono::milliseconds(ms), predicate);
}
} // namespace

void visit_monitor_roots(gc::GcVisitObjectRoot visit, void* data)
{
    for (auto& p : locks)
        visit(p.first, data);
}

bool Monitor::monitor_try_enter(RtObject* obj, int32_t timeout)
{
    auto& r = locks[obj];
    if (r.owner && r.owner != &context)
    {
        if (!timeout)
            return false;
        ++r.contenders;
        bool success = wait_until(timeout, [&] { return !r.owner; });
        --r.contenders;
        if (!success)
            return false;
    }
    r.owner = &context;
    ++r.depth;
    return true;
}

void Monitor::enter(RtObject* obj)
{
    monitor_try_enter(obj, -1);
}

void Monitor::exit(RtObject* obj)
{
    auto& r = locks.at(obj);
    if (--r.depth)
        return;
    r.owner = nullptr;
    if (r.contenders)
        changed.notify_all();
    else if (r.sleepers.empty())
        locks.erase(obj);
}

bool Monitor::monitor_test_synchronized(RtObject* obj)
{
    auto it = locks.find(obj);
    return it != locks.end() && it->second.owner;
}

bool Monitor::monitor_test_owner(RtObject* obj)
{
    auto it = locks.find(obj);
    return it != locks.end() && it->second.owner == &context;
}

void Monitor::monitor_pulse(RtObject* obj)
{
    for (auto& ready : locks.at(obj).sleepers)
        if (!ready)
        {
            ready = true;
            changed.notify_all();
            break;
        }
}

void Monitor::monitor_pulse_all(RtObject* obj)
{
    for (auto& ready : locks.at(obj).sleepers)
        ready = true;
    changed.notify_all();
}

bool Monitor::monitor_wait(RtObject* obj, int32_t ms)
{
    auto& r = locks.at(obj);
    auto pos = r.sleepers.insert(r.sleepers.end(), false);
    auto depth = r.depth;
    r.depth = 1;
    exit(obj);
    bool signaled = wait_until(ms, [&] { return *pos; });
    r.sleepers.erase(pos);
    enter(obj);
    r.depth = depth;
    return signaled;
}

void Monitor::monitor_try_enter_with_atomic_var(RtObject* obj, int32_t ms, bool* taken)
{
    *taken = monitor_try_enter(obj, ms);
}
} // namespace leanclr::vm
