#pragma once

#if defined(LEANCLR_EXECUTION_FULL)
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace leanclr::vm
{
// FIFO admission lets a polling mutator hand ownership to a queued collector
// or another thread without immediately reacquiring the VM.
class Execution
{
    std::mutex mutex;
    std::condition_variable changed;
    uint64_t next = 0;
    uint64_t serving = 0;
    std::atomic<unsigned> waiters{0};

  public:
    static thread_local bool owned;

    bool requested() const
    {
        return waiters.load(std::memory_order_relaxed) != 0;
    }

    void lock()
    {
        assert(!owned);
        std::unique_lock<std::mutex> guard(mutex);
        const auto ticket = next++;
        if (ticket != serving)
        {
            waiters.fetch_add(1, std::memory_order_relaxed);
            changed.wait(guard, [&] { return serving == ticket; });
            waiters.fetch_sub(1, std::memory_order_relaxed);
        }
        owned = true;
    }

    void unlock()
    {
        assert(owned);
        std::lock_guard<std::mutex> guard(mutex);
        owned = false;
        ++serving;
        if (requested())
            changed.notify_all();
    }
};

extern Execution execution;

class ManagedExecutionScope
{
    bool acquired = !Execution::owned;

  public:
    ManagedExecutionScope()
    {
        if (acquired)
            execution.lock();
    }

    ~ManagedExecutionScope()
    {
        if (acquired)
            execution.unlock();
    }

    ManagedExecutionScope(const ManagedExecutionScope&) = delete;
};

class NativeWaitScope
{
    bool released;

  public:
    explicit NativeWaitScope(bool release = true) : released(release && Execution::owned)
    {
        if (released)
            execution.unlock();
    }

    ~NativeWaitScope()
    {
        if (released)
            execution.lock();
    }

    NativeWaitScope(const NativeWaitScope&) = delete;
};
} // namespace leanclr::vm
#endif
