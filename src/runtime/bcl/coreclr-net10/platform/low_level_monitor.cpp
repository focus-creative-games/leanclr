#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && !defined(LEANCLR_PLATFORM_WIN)
#include "kernel32.h"
#include "alloc/general_allocation.h"
#include "platform/rt_sys.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

namespace leanclr::platform
{
namespace
{
// CoreLib owns the unmanaged CRITICAL_SECTION and pointer-sized CONDITION_VARIABLE storage.
// Keep native mutex sizes independent of the Windows ABI of those fields.
template <class T>
T* load_pointer(void* slot)
{
    T* value;
    std::memcpy(&value, slot, sizeof(value));
    return value;
}

template <class T>
void store_pointer(void* slot, T* value)
{
    std::memcpy(slot, &value, sizeof(value));
}

struct Waiter
{
    std::condition_variable changed;
    Waiter* next;
    bool signaled = false;
};

std::mutex condition_lock;
} // namespace

void Kernel32::initialize_critical_section(void* section)
{
    auto* mutex = alloc::GeneralAllocation::require_allocation(alloc::GeneralAllocation::new_any<std::recursive_mutex>());
    store_pointer(section, mutex);
}

void Kernel32::delete_critical_section(void* section)
{
    alloc::GeneralAllocation::delete_any(load_pointer<std::recursive_mutex>(section));
    store_pointer<std::recursive_mutex>(section, nullptr);
}

void Kernel32::enter_critical_section(void* section)
{
    auto* mutex = load_pointer<std::recursive_mutex>(section);
    if (mutex->try_lock())
        return;
    vm::NativeWaitScope native;
    mutex->lock();
}

void Kernel32::leave_critical_section(void* section)
{
    load_pointer<std::recursive_mutex>(section)->unlock();
}

void Kernel32::initialize_condition_variable(void* condition)
{
    store_pointer<Waiter>(condition, nullptr);
}

bool Kernel32::sleep_condition_variable_cs(void* condition, void* section, int32_t milliseconds)
{
    auto* mutex = load_pointer<std::recursive_mutex>(section);
    bool signaled;
    {
        vm::NativeWaitScope native;
        Waiter waiter;
        std::unique_lock<std::mutex> lock(condition_lock);
        waiter.next = load_pointer<Waiter>(condition);
        store_pointer(condition, &waiter);
        mutex->unlock();
        auto ready = [&] { return waiter.signaled || vm::Thread::stopping_worker(); };
        if (milliseconds < 0 && !vm::Thread::is_runtime_worker())
            waiter.changed.wait(lock, ready);
        else
        {
            using Clock = std::chrono::steady_clock;
            const auto deadline = milliseconds < 0 ? Clock::time_point::max() : Clock::now() + std::chrono::milliseconds(milliseconds);
            while (!ready() && Clock::now() < deadline)
            {
                auto wake = vm::Thread::is_runtime_worker() ? std::min(deadline, Clock::now() + std::chrono::milliseconds(250)) : deadline;
                waiter.changed.wait_until(lock, wake);
            }
        }
        signaled = waiter.signaled;
        auto* head = load_pointer<Waiter>(condition);
        if (head == &waiter)
            store_pointer(condition, waiter.next);
        else
        {
            while (head->next != &waiter)
                head = head->next;
            head->next = waiter.next;
        }
        lock.unlock();
        mutex->lock();
    }
    if (!signaled)
        RtSys::set_last_win32_error(1460); // ERROR_TIMEOUT
    return signaled;
}

void Kernel32::wake_condition_variable(void* condition)
{
    std::lock_guard<std::mutex> lock(condition_lock);
    for (auto* w = load_pointer<Waiter>(condition); w; w = w->next)
    {
        if (!w->signaled)
        {
            w->signaled = true;
            w->changed.notify_one();
            break;
        }
    }
}
} // namespace leanclr::platform
#endif
