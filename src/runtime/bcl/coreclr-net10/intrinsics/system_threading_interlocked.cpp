#include "bcl/coreclr-net10/managed_layouts.h"
#include "system_threading_interlocked.h"

#include "core/rt_err.h"
#include "interp/eval_stack_op.h"
#include "vm/object.h"
#include <atomic>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace leanclr
{
namespace intrinsics
{
using namespace leanclr::metadata;
using namespace leanclr::interp;

// ============================================
// Exchange Object Implementation
// ============================================

RtResult<vm::RtObject*> SystemThreadingInterlocked::exchange_object(vm::RtObject** location, vm::RtObject* value) noexcept
{
    if (location == nullptr)
    {
        RET_ERR(RtErr::NullReference);
    }

    vm::RtObject* old = *location;
    *location = value;
    RET_OK(old);
}

/// @CUSTOM
/// @intrinsic: System.Threading.Interlocked::Exchange(System.Object&,System.Object)
static RtResultVoid exchange_object_invoker(RtManagedMethodPointer _method_pointer, const RtMethodInfo* _method, const RtStackObject* params,
                                            RtStackObject* ret) noexcept
{
    vm::RtObject** location = EvalStackOp::get_param<vm::RtObject**>(params, 0);
    vm::RtObject* value = EvalStackOp::get_param<vm::RtObject*>(params, 1);

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtObject*, old, SystemThreadingInterlocked::exchange_object(location, value));
    EvalStackOp::set_return(ret, old);
    RET_VOID_OK();
}

// The byte and ushort overloads in CoreLib call themselves and require runtime intrinsics.
template <class T, bool Compare>
static RtResultVoid exchange_narrow(RtManagedMethodPointer, const RtMethodInfo*, const RtStackObject* params, RtStackObject* ret) noexcept
{
    T* location = EvalStackOp::get_param<T*>(params, 0);
    if (!location)
        RET_ERR(RtErr::NullReference);
    T value = EvalStackOp::get_param<T>(params, 1);
    T old;
    if constexpr (Compare)
    {
        old = EvalStackOp::get_param<T>(params, 2);
#ifdef _MSC_VER
        if constexpr (sizeof(T) == 1)
            old = _InterlockedCompareExchange8(reinterpret_cast<volatile char*>(location), value, old);
        else
            old = _InterlockedCompareExchange16(reinterpret_cast<volatile short*>(location), value, old);
#else
        __atomic_compare_exchange_n(location, &old, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
#endif
    }
    else
    {
#ifdef _MSC_VER
        if constexpr (sizeof(T) == 1)
            old = _InterlockedExchange8(reinterpret_cast<volatile char*>(location), value);
        else
            old = _InterlockedExchange16(reinterpret_cast<volatile short*>(location), value);
#else
        old = __atomic_exchange_n(location, value, __ATOMIC_SEQ_CST);
#endif
    }
    EvalStackOp::set_return(ret, static_cast<int32_t>(old));
    RET_VOID_OK();
}

// CoreLib Add adds the operand to this previous value. Use unsigned arithmetic for CLI wraparound.
template <typename T>
static RtResultVoid exchange_add(RtManagedMethodPointer, const RtMethodInfo*, const RtStackObject* args, RtStackObject* ret) noexcept
{
    auto* location = EvalStackOp::get_param<T*>(args, 0);
    if (!location)
        RET_ERR(RtErr::NullReference);
    const T value = EvalStackOp::get_param<T>(args, 1);
#if defined(LEANCLR_EXECUTION_FULL) && defined(_MSC_VER)
    T old;
    if constexpr (sizeof(T) == 4)
        old = static_cast<T>(_InterlockedExchangeAdd(reinterpret_cast<volatile long*>(location), static_cast<long>(value)));
    else
        old = static_cast<T>(_InterlockedExchangeAdd64(reinterpret_cast<volatile __int64*>(location), static_cast<__int64>(value)));
#elif defined(LEANCLR_EXECUTION_FULL)
    const T old = __atomic_fetch_add(location, value, __ATOMIC_SEQ_CST);
#else
    const T old = *location;
    *location = old + value;
#endif
    EvalStackOp::set_return(ret, old);
    RET_VOID_OK();
}

// ============================================
// MemoryBarrier Implementation
// ============================================

RtResultVoid SystemThreadingInterlocked::memory_barrier() noexcept
{
    std::atomic_thread_fence(std::memory_order_seq_cst);
    RET_VOID_OK();
}

/// @intrinsic: System.Threading.Interlocked::MemoryBarrier
static RtResultVoid memory_barrier_invoker(RtManagedMethodPointer _method_pointer, const RtMethodInfo* _method, const RtStackObject* _params,
                                           RtStackObject* _ret) noexcept
{
    return SystemThreadingInterlocked::memory_barrier();
}

// ============================================
// Intrinsic Registration
// ============================================

static vm::IntrinsicEntry s_intrinsic_entries_system_threading_interlocked[] = {
    {"System.Threading.Volatile::ReadBarrier()", nullptr, memory_barrier_invoker},
    {"System.Threading.Volatile::WriteBarrier()", nullptr, memory_barrier_invoker},
    {"System.Threading.Interlocked::ExchangeAdd(System.Int32&,System.Int32)", nullptr, exchange_add<uint32_t>},
    {"System.Threading.Interlocked::ExchangeAdd(System.Int64&,System.Int64)", nullptr, exchange_add<uint64_t>},
    {"System.Threading.Interlocked::Exchange(System.Byte&,System.Byte)", nullptr, exchange_narrow<uint8_t, false>},
    {"System.Threading.Interlocked::CompareExchange(System.Byte&,System.Byte,System.Byte)", nullptr, exchange_narrow<uint8_t, true>},
    {"System.Threading.Interlocked::Exchange(System.UInt16&,System.UInt16)", nullptr, exchange_narrow<uint16_t, false>},
    {"System.Threading.Interlocked::CompareExchange(System.UInt16&,System.UInt16,System.UInt16)", nullptr, exchange_narrow<uint16_t, true>},
    {"System.Threading.Interlocked::Exchange(System.Object&,System.Object)", (vm::IntrinsicFunction)&SystemThreadingInterlocked::exchange_object,
     exchange_object_invoker},
    {"System.Threading.Interlocked::MemoryBarrier()", (vm::IntrinsicFunction)&SystemThreadingInterlocked::memory_barrier, memory_barrier_invoker},
    {"System.Threading.Interlocked::MemoryBarrier", (vm::IntrinsicFunction)&SystemThreadingInterlocked::memory_barrier, memory_barrier_invoker},
};

utils::Span<vm::IntrinsicEntry> SystemThreadingInterlocked::get_intrinsic_entries() noexcept
{
    return utils::Span<vm::IntrinsicEntry>(s_intrinsic_entries_system_threading_interlocked,
                                           sizeof(s_intrinsic_entries_system_threading_interlocked) / sizeof(vm::IntrinsicEntry));
}

} // namespace intrinsics
} // namespace leanclr
