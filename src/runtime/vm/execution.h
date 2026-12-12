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
    unsigned admission_waiters = 0;

    // Closed loops capture all receivers at entry. Open graphs lock the current
    // receiver before accessing its fields and release it before parking.
    struct Claim
    {
        const void* receivers[8];
        size_t count;
        bool writer;
        bool graph;
        std::mutex* stripe;
        Claim* next;
    };

    static thread_local Claim local;
    Claim* active = nullptr;
    uint64_t overlapping_array_claims = 0;

    bool compatible() const
    {
        for (auto* p = active; p; p = p->next)
        {
            if (!local.writer && !p->writer)
                continue;
            if (local.graph || p->graph)
            {
                if (local.graph != p->graph)
                    return false;
                continue;
            }
            for (size_t i = 0; i < local.count; ++i)
                for (size_t j = 0; j < p->count; ++j)
                    if (local.receivers[i] && local.receivers[i] == p->receivers[j])
                        return false;
        }
        return true;
    }

    static void release_stripe()
    {
        if (local.stripe)
        {
            local.stripe->unlock();
            local.stripe = nullptr;
        }
    }

    void withdraw()
    {
        release_stripe();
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
            ++admission_waiters;
            changed.wait(guard, ready);
            --admission_waiters;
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

    void share(const void* const* receivers, size_t count, bool writer, bool graph = false)
    {
        assert(owned && count && count <= 8);
        for (size_t i = 0; i < count; ++i)
            local.receivers[i] = receivers[i];
        local.count = count;
        local.writer = writer;
        local.graph = graph;
        std::unique_lock<std::mutex> guard(mutex);
        owned = false;
        ++serving;
        changed.notify_all();
        publish(guard);
    }

    void touch_receiver(const void* receiver)
    {
        if (!shared)
            return;
        assert(local.graph);
        static std::mutex stripes[256];
        auto address = reinterpret_cast<uintptr_t>(receiver);
        auto* next_stripe = &stripes[((address >> 3) ^ (address >> 12)) & 255];
        if (local.stripe == next_stripe)
            return;
        if (local.stripe)
            local.stripe->unlock();
        if (!next_stripe->try_lock())
        {
            waiters.fetch_add(1, std::memory_order_relaxed);
            next_stripe->lock();
            waiters.fetch_sub(1, std::memory_order_relaxed);
        }
        local.stripe = next_stripe;
    }

    void poll_shared()
    {
        assert(shared);
        std::unique_lock<std::mutex> guard(mutex);
        if (!admission_waiters)
        {
            release_stripe();
            return;
        }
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

    void request_terminal_poll()
    {
        waiters.fetch_add(1, std::memory_order_relaxed);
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
class ParallelHeapScope
{
    const void* const* receivers;
    size_t count;
    bool writer;
    bool graph;

  public:
    ParallelHeapScope(const void* const* objects, size_t n, bool writes, bool open_graph = false)
        : receivers(objects), count(n), writer(writes), graph(open_graph)
    {
    }

    void poll()
    {
        if (Execution::shared)
            execution.poll_shared();
        else if (Execution::owned)
            execution.share(receivers, count, writer, graph);
    }

    ~ParallelHeapScope()
    {
        execution.end_shared();
    }

    ParallelHeapScope(const ParallelHeapScope&) = delete;
};

using ParallelArrayScope = ParallelHeapScope;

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
