#include <iterator>
#include "vm/execution.h"
#include "bcl/mono/managed_layouts.h"
#include "system_threading_threadpool.h"

namespace leanclr
{
namespace icalls
{
namespace
{

int32_t g_min_worker = 1;
int32_t g_min_completion_port = 1;
int& g_max_worker = vm::pool_limit;
int32_t g_max_completion_port = 1000;
} // namespace

RtResult<bool> SystemThreadingThreadPool::set_min_threads_native(int32_t worker_threads, int32_t completion_port_threads) noexcept
{
    if (worker_threads <= 0 || completion_port_threads <= 0 || worker_threads > g_max_worker || completion_port_threads > g_max_completion_port)
        RET_OK(false);
    g_min_worker = worker_threads;
    g_min_completion_port = completion_port_threads;
    RET_OK(true);
}

/// @icall: System.Threading.ThreadPool::SetMinThreadsNative(System.Int32,System.Int32)
static RtResultVoid set_min_threads_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                   interp::RtStackObject* ret) noexcept
{
    int32_t w = EvalStackOp::get_param<int32_t>(params, 0);
    int32_t c = EvalStackOp::get_param<int32_t>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingThreadPool::set_min_threads_native(w, c));
    EvalStackOp::set_return(ret, static_cast<int32_t>(result));
    RET_VOID_OK();
}

RtResult<bool> SystemThreadingThreadPool::set_max_threads_native(int32_t worker_threads, int32_t completion_port_threads) noexcept
{
    if (worker_threads < g_min_worker || completion_port_threads < g_min_completion_port || worker_threads < vm::pool_busy() || worker_threads > 32767 ||
        completion_port_threads > 32767)
        RET_OK(false);
    vm::resize_pool(worker_threads);
    g_max_completion_port = completion_port_threads;
    RET_OK(true);
}

/// @icall: System.Threading.ThreadPool::SetMaxThreadsNative(System.Int32,System.Int32)
static RtResultVoid set_max_threads_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                   interp::RtStackObject* ret) noexcept
{
    int32_t w = EvalStackOp::get_param<int32_t>(params, 0);
    int32_t c = EvalStackOp::get_param<int32_t>(params, 1);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, result, SystemThreadingThreadPool::set_max_threads_native(w, c));
    EvalStackOp::set_return(ret, static_cast<int32_t>(result));
    RET_VOID_OK();
}

RtResultVoid SystemThreadingThreadPool::get_min_threads_native(int32_t* worker_threads, int32_t* completion_port_threads) noexcept
{
    if (worker_threads != nullptr)
        *worker_threads = g_min_worker;
    if (completion_port_threads != nullptr)
        *completion_port_threads = g_min_completion_port;
    RET_VOID_OK();
}

/// @icall: System.Threading.ThreadPool::GetMinThreadsNative(System.Int32&,System.Int32&)
static RtResultVoid get_min_threads_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                   interp::RtStackObject* /*ret*/) noexcept
{
    int32_t* w = EvalStackOp::get_param<int32_t*>(params, 0);
    int32_t* c = EvalStackOp::get_param<int32_t*>(params, 1);
    return SystemThreadingThreadPool::get_min_threads_native(w, c);
}

RtResultVoid SystemThreadingThreadPool::get_max_threads_native(int32_t* worker_threads, int32_t* completion_port_threads) noexcept
{
    if (worker_threads != nullptr)
        *worker_threads = g_max_worker;
    if (completion_port_threads != nullptr)
        *completion_port_threads = g_max_completion_port;
    RET_VOID_OK();
}

/// @icall: System.Threading.ThreadPool::GetMaxThreadsNative(System.Int32&,System.Int32&)
static RtResultVoid get_max_threads_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                   interp::RtStackObject* /*ret*/) noexcept
{
    int32_t* w = EvalStackOp::get_param<int32_t*>(params, 0);
    int32_t* c = EvalStackOp::get_param<int32_t*>(params, 1);
    return SystemThreadingThreadPool::get_max_threads_native(w, c);
}

RtResultVoid SystemThreadingThreadPool::get_available_threads_native(int32_t* worker_threads, int32_t* completion_port_threads) noexcept
{
    if (worker_threads != nullptr)
        *worker_threads = g_max_worker - vm::pool_busy();
    if (completion_port_threads != nullptr)
        *completion_port_threads = g_max_completion_port;
    RET_VOID_OK();
}

/// @icall: System.Threading.ThreadPool::GetAvailableThreadsNative(System.Int32&,System.Int32&)
static RtResultVoid get_available_threads_native_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* params,
                                                         interp::RtStackObject* /*ret*/) noexcept
{
    int32_t* w = EvalStackOp::get_param<int32_t*>(params, 0);
    int32_t* c = EvalStackOp::get_param<int32_t*>(params, 1);
    return SystemThreadingThreadPool::get_available_threads_native(w, c);
}

RtResult<bool> SystemThreadingThreadPool::request_worker_thread() noexcept
{
    if (!vm::request_pool_worker())
        RET_ERR(RtErr::NotSupported);
    RET_OK(true);
}

static RtResultVoid invoke_RequestWorkerThread(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                               interp::RtStackObject* r) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, value, SystemThreadingThreadPool::request_worker_thread());
    EvalStackOp::set_return(r, int32_t(value));
    RET_VOID_OK();
}

RtResult<bool> SystemThreadingThreadPool::notify_work_item_complete() noexcept
{
    RET_OK(true);
}

static RtResultVoid invoke_NotifyWorkItemComplete(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                                  interp::RtStackObject* r) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, value, SystemThreadingThreadPool::notify_work_item_complete());
    EvalStackOp::set_return(r, int32_t(value));
    RET_VOID_OK();
}

RtResultVoid SystemThreadingThreadPool::initialize_vm_tp(bool* tracking) noexcept
{
    if (!tracking)
        RET_ERR(RtErr::NullReference);
    *tracking = false;
    RET_VOID_OK();
}

static RtResultVoid invoke_InitializeVMTp(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                          interp::RtStackObject* r) noexcept
{
    return SystemThreadingThreadPool::initialize_vm_tp(EvalStackOp::get_param<bool*>(p, 0));
}

RtResultVoid SystemThreadingThreadPool::notify_work_item_queued() noexcept
{
    RET_VOID_OK();
}

static RtResultVoid invoke_NotifyWorkItemQueued(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                                interp::RtStackObject* r) noexcept
{
    return SystemThreadingThreadPool::notify_work_item_queued();
}

RtResultVoid SystemThreadingThreadPool::notify_work_item_progress_native() noexcept
{
    RET_VOID_OK();
}

static RtResultVoid invoke_NotifyWorkItemProgressNative(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* p,
                                                        interp::RtStackObject* r) noexcept
{
    return SystemThreadingThreadPool::notify_work_item_progress_native();
}

static vm::InternalCallEntry s_internal_call_entries_system_threading_threadpool[] = {
    {"System.Threading.ThreadPool::RequestWorkerThread()", (vm::InternalCallFunction)&SystemThreadingThreadPool::request_worker_thread,
     invoke_RequestWorkerThread},
    {"System.Threading.ThreadPool::NotifyWorkItemComplete()", (vm::InternalCallFunction)&SystemThreadingThreadPool::notify_work_item_complete,
     invoke_NotifyWorkItemComplete},
    {"System.Threading.ThreadPool::InitializeVMTp(System.Boolean&)", (vm::InternalCallFunction)&SystemThreadingThreadPool::initialize_vm_tp,
     invoke_InitializeVMTp},
    {"System.Threading.ThreadPool::NotifyWorkItemQueued()", (vm::InternalCallFunction)&SystemThreadingThreadPool::notify_work_item_queued,
     invoke_NotifyWorkItemQueued},
    {"System.Threading.ThreadPool::NotifyWorkItemProgressNative()", (vm::InternalCallFunction)&SystemThreadingThreadPool::notify_work_item_progress_native,
     invoke_NotifyWorkItemProgressNative},

    {"System.Threading.ThreadPool::SetMinThreadsNative(System.Int32,System.Int32)",
     (vm::InternalCallFunction)&SystemThreadingThreadPool::set_min_threads_native, set_min_threads_native_invoker},
    {"System.Threading.ThreadPool::SetMaxThreadsNative(System.Int32,System.Int32)",
     (vm::InternalCallFunction)&SystemThreadingThreadPool::set_max_threads_native, set_max_threads_native_invoker},
    {"System.Threading.ThreadPool::GetMinThreadsNative(System.Int32&,System.Int32&)",
     (vm::InternalCallFunction)&SystemThreadingThreadPool::get_min_threads_native, get_min_threads_native_invoker},
    {"System.Threading.ThreadPool::GetMaxThreadsNative(System.Int32&,System.Int32&)",
     (vm::InternalCallFunction)&SystemThreadingThreadPool::get_max_threads_native, get_max_threads_native_invoker},
    {"System.Threading.ThreadPool::GetAvailableThreadsNative(System.Int32&,System.Int32&)",
     (vm::InternalCallFunction)&SystemThreadingThreadPool::get_available_threads_native, get_available_threads_native_invoker},
};

utils::Span<vm::InternalCallEntry> SystemThreadingThreadPool::get_internal_call_entries() noexcept
{
    return utils::Span<vm::InternalCallEntry>(s_internal_call_entries_system_threading_threadpool,
                                              std::size(s_internal_call_entries_system_threading_threadpool));
}

} // namespace icalls
} // namespace leanclr
