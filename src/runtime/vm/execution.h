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

    // A loop can only touch the receivers captured before it leaves exclusive
    // execution. Each native thread owns its claim until it rejoins the VM.
    struct Claim
    {
        const void* receivers[8];
        size_t count;
        bool writer;
        Claim* next;
    };

    static thread_local Claim local;
    Claim* active = nullptr;
    uint64_t overlapping_array_claims = 0;

    bool compatible() const
    {
        for (auto* p = active; p; p = p->next)
            if (local.writer || p->writer)
                for (size_t i = 0; i < local.count; ++i)
                    for (size_t j = 0; j < p->count; ++j)
                        if (local.receivers[i] && local.receivers[i] == p->receivers[j])
                            return false;
        return true;
    }

    void withdraw()
    {
        auto** link = &active;
        while (*link != &local)
            link = &(*link)->next;
        *link = local.next;
        shared = false;
        changed.notify_all();
    }

    void admit(std::unique_lock<std::mutex>& guard, bool parallel)
    {
        const auto ticket = next++;
        auto ready = [&] { return ticket == serving && (parallel ? compatible() : !active); };
        if (!ready())
        {
            waiters.fetch_add(1, std::memory_order_relaxed);
            changed.wait(guard, ready);
            waiters.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    void publish(std::unique_lock<std::mutex>& guard)
    {
        admit(guard, true);
        if (active)
            ++overlapping_array_claims;
        local.next = active;
        active = &local;
        shared = true;
        ++serving;
        changed.notify_all();
    }

  public:
    static thread_local bool owned;
    static thread_local bool shared;

    void share(const void* const* receivers, size_t count, bool writer)
    {
        assert(owned && count && count <= 8);
        for (size_t i = 0; i < count; ++i)
            local.receivers[i] = receivers[i];
        local.count = count;
        local.writer = writer;
        std::unique_lock<std::mutex> guard(mutex);
        owned = false;
        ++serving;
        changed.notify_all();
        publish(guard);
    }

    void poll_shared()
    {
        assert(shared);
        std::unique_lock<std::mutex> guard(mutex);
        withdraw();
        publish(guard);
    }

    void end_shared()
    {
        if (shared)
            lock();
    }

    uint64_t overlap_count()
    {
        std::lock_guard<std::mutex> guard(mutex);
        return overlapping_array_claims;
    }

    bool requested() const
    {
        return waiters.load(std::memory_order_relaxed) != 0;
    }

    void lock()
    {
        assert(!owned);
        std::unique_lock<std::mutex> guard(mutex);
        if (shared)
            withdraw();
        admit(guard, false);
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

// Generated loops install this guard after publishing their stable GC roots.
class ParallelArrayScope
{
    const void* const* receivers;
    size_t count;
    bool writer;

  public:
    ParallelArrayScope(const void* const* objects, size_t n, bool writes) : receivers(objects), count(n), writer(writes)
    {
    }

    void poll()
    {
        if (Execution::shared)
            execution.poll_shared();
        else if (Execution::owned)
            execution.share(receivers, count, writer);
    }

    ~ParallelArrayScope()
    {
        execution.end_shared();
    }

    ParallelArrayScope(const ParallelArrayScope&) = delete;
};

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
