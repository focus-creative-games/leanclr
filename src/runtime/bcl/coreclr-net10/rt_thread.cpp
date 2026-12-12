#include "managed_layouts.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include "vm/execution.h"
#include <algorithm>
#include <vector>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sched.h>
#endif
#endif

#include "vm/rt_managed_types.h"
#include "vm/rt_thread.h"
#include "vm/object.h"
#include "vm/class.h"
#include "vm/appdomain.h"
#include "alloc/general_allocation.h"
#include "gc/gc_roots.h"

namespace leanclr
{
namespace vm
{
#if defined(LEANCLR_EXECUTION_FULL)
static thread_local RtThread* g_current_thread = nullptr;
static std::vector<RtThread*> attached_threads;
#else
static RtThread* g_current_thread = nullptr;
#endif
static int32_t g_priority = static_cast<int32_t>(ThreadPriority::Normal);

void register_threading_gc_roots()
{
#if defined(LEANCLR_EXECUTION_FULL)
    gc::GcRoots::register_visit_object_roots(
        [](gc::GcVisitObjectRoot visit, void* data)
        {
            for (auto* thread : attached_threads)
                visit(thread, data);
        });
#else
    gc::GcRoots::register_slot(reinterpret_cast<RtObject**>(&g_current_thread));
#endif
}

RtThread* Thread::get_current_thread()
{
    assert(g_current_thread != nullptr);
    return g_current_thread;
}

RtThread* Thread::get_main_thread()
{
#if defined(LEANCLR_EXECUTION_FULL)
    return attached_threads.empty() ? nullptr : attached_threads.front();
#else
    assert(g_current_thread != nullptr);
    return g_current_thread;
#endif
}

bool Thread::is_vm_thread(RtThread* thread)
{
#if defined(LEANCLR_EXECUTION_FULL)
    return std::find(attached_threads.begin(), attached_threads.end(), thread) != attached_threads.end();
#else
    return true;
#endif
}

void Thread::setup_internal_thread(RtThread* thread)
{
    assert(thread != nullptr);
    // Bootstrap the main managed thread before CoreLib requests its native handle.
#if defined(LEANCLR_EXECUTION_FULL)
    thread->managed_thread_id = next_managed_id();
#else
    thread->managed_thread_id = 1;
#endif
    thread->priority = static_cast<int32_t>(ThreadPriority::Normal);
}

RtThread* Thread::attach_current_thread(RtAppDomain* app_domain)
{
    assert(g_current_thread == nullptr);

    // Get thread class from corlib
    auto thread_class = Class::get_corlib_types().cls_thread;
    assert(thread_class != nullptr);
    auto init_result = Class::initialize_all(thread_class);
    assert(init_result.is_ok());
    (void)init_result;

    // Create thread object
    auto allocated = LEANCLR_NEWOBJ_INTERNAL(thread_class, "Thread::attach_current_thread");
    if (allocated.is_err())
        return nullptr;
    auto* thread_obj = static_cast<RtThread*>(allocated.unwrap());

    setup_internal_thread(thread_obj);
#if defined(LEANCLR_EXECUTION_FULL)
    attach_managed_thread(thread_obj);
#else
    g_current_thread = thread_obj;
#endif
    return thread_obj;
}

#if defined(LEANCLR_EXECUTION_FULL)
int32_t Thread::next_managed_id()
{
    static uint32_t id = 0;
    return static_cast<int32_t>(++id);
}

bool Thread::has_current_thread()
{
    return g_current_thread != nullptr;
}

void Thread::attach_managed_thread(RtThread* thread)
{
    assert(Execution::owned && thread && !g_current_thread);
    attached_threads.push_back(thread);
    g_current_thread = thread;
}
#endif

void Thread::detach(RtThread* thread)
{
    assert(thread != nullptr && thread == g_current_thread);
#if defined(LEANCLR_EXECUTION_FULL)
    auto it = std::find(attached_threads.begin(), attached_threads.end(), thread);
    assert(it != attached_threads.end());
    attached_threads.erase(it);
#endif
    g_current_thread = nullptr;
}

RtThread** Thread::get_all_attached_threads(size_t* size)
{
    assert(size != nullptr);
    assert(g_current_thread != nullptr);
#if defined(LEANCLR_EXECUTION_FULL)
    *size = attached_threads.size();
    return attached_threads.data();
#else
    *size = 1;
    return &g_current_thread;
#endif
}

RtResultVoid Thread::construct_internal_thread(RtThread*)
{
    RET_ERR(RtErr::NotSupported);
}

RtResultVoid Thread::free_internal_thread(vm::RtInternalThread* this_thread)
{
    if (this_thread == nullptr)
    {
        RET_VOID_OK();
    }

    // Free name string (UTF-16) if allocated
    if (this_thread->name_chars != nullptr)
    {
        alloc::GeneralAllocation::free((void*)this_thread->name_chars);
        this_thread->name_chars = nullptr;
    }
    this_thread->name_length = 0;

    // Free native thread handle if allocated
    if (this_thread->handle != nullptr)
    {
        alloc::GeneralAllocation::free(this_thread->handle);
        this_thread->handle = nullptr;
    }
    this_thread->state = RtThreadState::Stopped;

    // NOTE: Other resources not freed as per Rust implementation:
    // - long_lived->sync_block_cache
    // - long_lived->culture_info

    RET_VOID_OK();
}

void Thread::sleep(int32_t milliseconds)
{
    // No-op for wasm
}

#if defined(LEANCLR_EXECUTION_FULL)
void Thread::spin_wait(int32_t iterations)
{
    if (iterations <= 0)
        return;
    NativeWaitScope wait(iterations > 64 || execution.requested());
    for (int32_t i = 0; i < iterations; ++i)
    {
#if defined(_WIN32)
        YieldProcessor();
#elif defined(__i386__) || defined(__x86_64__)
        __builtin_ia32_pause();
#elif defined(__aarch64__)
        __asm__ volatile("yield");
#else
        std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
    }
}
#endif

bool Thread::yield_internal()
{
#if defined(LEANCLR_EXECUTION_FULL)
    NativeWaitScope waiting;
#if defined(_WIN32)
    return SwitchToThread() != 0;
#else
    return sched_yield() == 0;
#endif
#else
    return false;
#endif
}

void Thread::set_state(RtInternalThread* thread, RtThreadState state)
{
    assert(thread != nullptr);
    thread->state = state;
}

void Thread::clear_state(RtInternalThread* thread, RtThreadState state)
{
    assert(thread != nullptr);
    auto current = static_cast<int32_t>(thread->state);
    auto state_value = static_cast<int32_t>(state);
    thread->state = static_cast<RtThreadState>(current & ~state_value);
}

RtThreadState Thread::get_state(RtInternalThread* thread)
{
    assert(thread != nullptr);
    return thread->state;
}

int32_t Thread::get_system_max_stack_size()
{
    return 2 * 1024 * 1024; // 2 MB
}

int32_t Thread::get_priority_native(RtThread* thread)
{
    // thread parameter unused for now
    return g_priority;
}

void Thread::set_priority_native(RtThread* thread, int32_t priority)
{
    // thread parameter unused for now
    g_priority = priority;
}

void Thread::set_default_affinity_mask(int64_t affinity_mask)
{
}

struct StartData
{
    RtThread* m_Thread;
    RtAppDomain* m_Domain;
    RtMulticastDelegate* m_Delegate;
    RtObject* m_StartArg;
    void* m_Semaphore;
};

static int32_t g_thread_id_counter = 0;

static int32_t get_next_thread_id()
{
    return ++g_thread_id_counter;
}

bool Thread::start_thread(RtThread*, vm::RtMulticastDelegate*)
{
    // Native worker threads are outside this single-thread profile.
    return false;
}

void Thread::abort(RtThread* thread)
{
    // TODO: Implement
}

RtResult<vm::RtObject*> Thread::get_abort_exception_state()
{
    RET_OK(nullptr);
}

} // namespace vm
} // namespace leanclr
