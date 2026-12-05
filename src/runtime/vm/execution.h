#pragma once
#include <atomic>
#include <unordered_map>

namespace leanclr::metadata
{
struct RtClass;
}

#include <mutex>
#include <condition_variable>
#include <vector>
#include <cstdint>

namespace leanclr
{
namespace interp
{
class MachineState;
struct MethodArgumentRoots;
struct IndirectArgumentRoots;
} // namespace interp

namespace codegen
{
class AotRootScope;
}

namespace vm
{
struct RtThread;
struct ObjectInvokeScope;
struct RtException;

// Closed heap kernels expose every possible receiver at entry. Claims
// live on the caller stack and are never acquired piecemeal.
struct HeapClaim
{
    const void* const* objects;
    size_t count;
    bool writer;
    bool graph = false;
    std::mutex* stripe = nullptr;

    void release_object()
    {
        if (stripe)
        {
            stripe->unlock();
            stripe = nullptr;
        }
    }

    // Open graphs protect one receiver at a time. Never hold two stripes
    // or retain a stripe while parking for GC.
    void touch(const void* object)
    {
        static std::mutex stripes[256];
        auto address = reinterpret_cast<uintptr_t>(object);
        auto* target = &stripes[((address >> 3) ^ (address >> 12)) & 255];
        if (target == stripe)
            return;
        release_object();
        target->lock();
        stripe = target;
    }

    HeapClaim* next = nullptr;

    bool conflicts(const HeapClaim& other) const
    {
        if (!writer && !other.writer)
            return false;
        // Two graph walkers synchronize through stripes. A closed
        // writer bypasses those locks and cannot overlap an open graph.
        if (graph || other.graph)
            return graph != other.graph;
        for (size_t i = 0; i < count; ++i)
            for (size_t j = 0; j < other.count; ++j)
                if (objects[i] && objects[i] == other.objects[j])
                    return true;
        return false;
    }
};

struct ThreadContext
{
    RtThread* thread = nullptr;
    RtException* exception = nullptr;
    interp::MachineState* machine = nullptr;
    codegen::AotRootScope* roots = nullptr;
    ObjectInvokeScope* objects = nullptr;
    interp::MethodArgumentRoots* direct = nullptr;
    interp::IndirectArgumentRoots* indirect = nullptr;
    ThreadContext* waiting_for = nullptr;
    std::unordered_map<const metadata::RtClass*, std::vector<uint8_t>>* statics = nullptr;
    void* flows = nullptr;
    bool owns = false;
    HeapClaim* heap = nullptr;
    unsigned ticks = 0;
    unsigned lane = 0;
    int64_t allocated = 0;
};

inline thread_local ThreadContext context;
inline std::vector<ThreadContext*> attached;

// FIFO admission prevents a tight loop from repeatedly reacquiring before
// a collector or a returning native thread. Mutable VM state requires ownership.
class Execution
{
    std::mutex mutex;
    std::condition_variable changed;
    uint64_t next = 0, serving = 0;
    std::atomic<unsigned> waiting{0};
    HeapClaim* active = nullptr;

    void drop(HeapClaim* claim)
    {
        claim->release_object();
        auto** link = &active;
        while (*link != claim)
            link = &(*link)->next;
        *link = claim->next;
        changed.notify_all();
    }

    bool available(HeapClaim& claim) const
    {
        for (auto* p = active; p; p = p->next)
            if (claim.conflicts(*p))
                return false;
        return true;
    }

  public:
    void lock()
    {
        std::unique_lock<std::mutex> l(mutex);
        if (context.heap)
        {
            drop(context.heap);
            context.heap = nullptr;
        }
        auto ticket = next++;
        waiting.fetch_add(1, std::memory_order_relaxed);
        changed.wait(l, [&] { return ticket == serving && !active; });
        waiting.fetch_sub(1, std::memory_order_relaxed);
        context.owns = true;
    }

    void unlock()
    {
        std::lock_guard<std::mutex> l(mutex);
        context.owns = false;
        ++serving;
        changed.notify_all();
    }

    // An exclusive ticket stays at the head until unlock. A compatible
    // shared ticket advances the queue immediately. GC and VM service
    // requests drain all readers before touching their published frames.
    void share(HeapClaim& claim)
    {
        std::unique_lock<std::mutex> l(mutex);
        if (context.owns)
        {
            context.owns = false;
            ++serving;
            changed.notify_all();
        }
        else
            drop(&claim);
        auto ticket = next++;
        waiting.fetch_add(1, std::memory_order_relaxed);
        changed.wait(l, [&] { return serving == ticket && available(claim); });
        waiting.fetch_sub(1, std::memory_order_relaxed);
        context.heap = &claim;
        claim.next = active;
        active = &claim;
        ++serving;
        changed.notify_all();
    }

    bool requested() const
    {
        return waiting.load(std::memory_order_relaxed) != 0;
    }
};

inline Execution execution;
inline unsigned workers = 0;

inline void touch_object(const void* obj)
{
    if (context.heap)
        context.heap->touch(obj);
}

inline void end_heap()
{
    if (context.heap)
        execution.lock();
}

class HeapScope
{
    HeapClaim claim;

  public:
    HeapScope(const void* const* objects, size_t count, bool writer, bool graph = false) : claim{objects, count, writer, graph}
    {
        if (context.owns)
            execution.share(claim);
    }

    ~HeapScope()
    {
        if (context.heap == &claim)
            end_heap();
    }

    HeapScope(const HeapScope&) = delete;
};

class NativeScope
{
    bool release = context.owns;

  public:
    NativeScope()
    {
        if (release)
            execution.unlock();
    }

    ~NativeScope()
    {
        if (release)
            execution.lock();
    }

    NativeScope(const NativeScope&) = delete;
};

class CallbackScope
{
    bool acquire = !context.owns;

  public:
    CallbackScope()
    {
        if (acquire)
            execution.lock();
    }

    ~CallbackScope()
    {
        if (acquire)
            execution.unlock();
    }

    CallbackScope(const CallbackScope&) = delete;
};

inline bool collection_due = false;
void collect_at_safepoint();

inline void poll()
{
    if (!context.owns)
    {
        if (context.heap && execution.requested() && (++context.ticks & 255) == 0)
            execution.share(*context.heap);
        return;
    }
    if (collection_due)
        collect_at_safepoint();
    if (execution.requested() && (++context.ticks & 63) == 0)
    {
        NativeScope yield;
    }
}

inline int32_t branch_offset(int32_t offset)
{
    if (offset <= 0)
        poll();
    return offset;
}
} // namespace vm
} // namespace leanclr
