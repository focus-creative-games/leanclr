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
    unsigned ticks = 0;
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

  public:
    void lock()
    {
        std::unique_lock<std::mutex> l(mutex);
        auto ticket = next++;
        waiting.fetch_add(1, std::memory_order_relaxed);
        changed.wait(l, [&] { return ticket == serving; });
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

    bool requested() const
    {
        return waiting.load(std::memory_order_relaxed) != 0;
    }
};

inline Execution execution;
inline unsigned workers = 0;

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
        return;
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
