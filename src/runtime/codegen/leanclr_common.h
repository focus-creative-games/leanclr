#pragma once
#include "vm/calli.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include "diagnostics/recorder.h"
#include "aot_result.h"
#include "interface_dispatch.h"

#include <cstdlib>
#include <cstring>
#include <limits>
#include <initializer_list>
#include <type_traits>
#include <algorithm>
#include "utils/integer_math.h"
#include "vm/rt_managed_types.h"
#include "vm/rt_exception.h"
#include "vm/method.h"
#include "vm/class.h"
#include "vm/object.h"
#include "gc/garbage_collector.h"
#include "gc/gc_config.h"
#include "vm/field.h"
#include "vm/runtime.h"
#include "vm/rt_array.h"
#include "vm/delegate.h"
#include "vm/reflection.h"
#include "vm/internal_calls.h"
#include "vm/pinvoke.h"
#include "vm/rt_string.h"
#include "vm/marshal.h"
#include "vmutils/stringbuilder.h"
#include "metadata/module_def.h"
#include "interp/interp_defs.h"
#include "interp/interpreter.h"
#include "interp/execution_helper.h"
#include "profile/profile.h"
#include "utils/string_builder.h"

#define LEANCLR_CODEGEN_DEBUG LEANCLR_DEBUG

#define LEANCLR_CODEGEN_LIKELY(expr) LEANCLR_LIKELY(expr)
#define LEANCLR_CODEGEN_UNLIKELY(expr) LEANCLR_UNLIKELY(expr)

#define LEANCLR_CODEGEN_ASSUME(expr) LEANCLR_ASSUME(expr)
#define LEANCLR_CODEGEN_ASSUME_NOT_NULL(ptr) LEANCLR_ASSUME_NOT_NULL(ptr)

#if LEANCLR_PGO_PROFILE
#define LEANCLR_CODEGEN_PROFILE_BEGIN_INVOCATION() leanclr::profile::Profile::next_invocation_id()
#define LEANCLR_CODEGEN_PROFILE_INTERFACE_RECEIVER(receiver, caller, offset)                                                \
    do                                                                                                                      \
    {                                                                                                                       \
        if (receiver)                                                                                                       \
            leanclr::profile::Profile::observe_interface_receiver(caller, offset, (receiver)->klass, __profile_invocation); \
    } while (0)
#define LEANCLR_CODEGEN_PROFILE_INC_CALL_COUNT(methodInfo)    \
    do                                                        \
    {                                                         \
        leanclr::codegen::profile_inc_call_count(methodInfo); \
    } while (0)

#define LEANCLR_CODEGEN_PROFILE_ADD_COST(methodInfo, cost)                           \
    do                                                                               \
    {                                                                                \
        leanclr::codegen::profile_add_cost(methodInfo, static_cast<uint32_t>(cost)); \
    } while (0)
#else
#define LEANCLR_CODEGEN_PROFILE_BEGIN_INVOCATION() uint64_t(0)
#define LEANCLR_CODEGEN_PROFILE_INTERFACE_RECEIVER(receiver, caller, offset) ((void)0)
#define LEANCLR_CODEGEN_PROFILE_INC_CALL_COUNT(methodInfo) ((void)0)
#define LEANCLR_CODEGEN_PROFILE_ADD_COST(methodInfo, cost) ((void)0)
#endif

#define LEANCLR_CODEGEN_THROW_ON_ERROR(retExpr, methodInfo, ip)                                          \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
    } while (0)

#define LEANCLR_CODEGEN_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip)                        \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = (decltype(retVar))__result.unwrap();                                                    \
    } while (0)

#define LEANCLR_CODEGEN_AUTO_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip)         \
    decltype((retExpr).unwrap()) retVar;                                                                 \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = __result.unwrap();                                                                      \
    } while (0)

#define LEANCLR_CODEGEN_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retType, retVar, retExpr, methodInfo, ip)     \
    retType retVar;                                                                                      \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = (retType)__result.unwrap();                                                             \
    } while (0)

#define LEANCLR_CODEGEN_RETURN(value) return value

#define LEANCLR_CODEGEN_RETURN_ERR(err) return err

#define LEANCLR_CODEGEN_RETURN_VOID() \
    do                                \
    {                                 \
        return leanclr::Unit{};       \
    } while (0)

#define LEANCLR_CODEGEN_THROW_RUNTIME_ERROR(err, methodInfo, ip)                   \
    do                                                                             \
    {                                                                              \
        leanclr::vm::Exception::raise_aot_error_as_exception(err, methodInfo, ip); \
        return leanclr::RtErr::ManagedException;                                   \
    } while (0)

#define LEANCLR_CODEGEN_CHECK_NOT_NULL_OR_THROW_NULL_REFERENCE_EXCEPTION(checkVar, methodInfo, ip)               \
    do                                                                                                           \
    {                                                                                                            \
        if (LEANCLR_CODEGEN_UNLIKELY(!(checkVar)))                                                               \
        {                                                                                                        \
            leanclr::vm::Exception::raise_aot_error_as_exception(leanclr::RtErr::NullReference, methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                             \
        }                                                                                                        \
    } while (0)

#define LEANCLR_CODEGEN_THROW_EXCEPTION(ex, methodInfo, ip)                                         \
    do                                                                                              \
    {                                                                                               \
        LEANCLR_CODEGEN_CHECK_NOT_NULL_OR_THROW_NULL_REFERENCE_EXCEPTION(ex, methodInfo, ip);       \
        leanclr::vm::Exception::raise_aot_exception((leanclr::vm::RtException*)ex, methodInfo, ip); \
        return leanclr::RtErr::ManagedException;                                                    \
    } while (0)

#define LEANCLR_CODEGEN_THROW_ON_ERROR(retExpr, methodInfo, ip)                                          \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
    } while (0)

#define LEANCLR_CODEGEN_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip)                        \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = (decltype(retVar))__result.unwrap();                                                    \
    } while (0)

#define LEANCLR_CODEGEN_AUTO_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip)         \
    decltype((retExpr).unwrap()) retVar;                                                                 \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = __result.unwrap();                                                                      \
    } while (0)

#define LEANCLR_CODEGEN_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retType, retVar, retExpr, methodInfo, ip)     \
    retType retVar;                                                                                      \
    do                                                                                                   \
    {                                                                                                    \
        auto&& __result = (retExpr);                                                                     \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                 \
        {                                                                                                \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, ip); \
            return leanclr::RtErr::ManagedException;                                                     \
        }                                                                                                \
        retVar = (retType)__result.unwrap();                                                             \
    } while (0)

#define LEANCLR_CODEGEN_DECLARING_ASSIGN_OR_THROW_ON_ERROR_WITHOUT_IP(retType, retVar, retExpr, methodInfo) \
    retType retVar;                                                                                         \
    do                                                                                                      \
    {                                                                                                       \
        auto&& __result = (retExpr);                                                                        \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                    \
        {                                                                                                   \
            leanclr::vm::Exception::raise_aot_error_as_exception(__result.unwrap_err(), methodInfo, 0);     \
            return leanclr::RtErr::ManagedException;                                                        \
        }                                                                                                   \
        retVar = (retType)__result.unwrap();                                                                \
    } while (0)

#if LEANCLR_FATAL_ON_RAISE_NOT_IMPLEMENTED_ERROR
#define LEANCLR_CODEGEN_RETURN_NOT_IMPLEMENTED_ERROR() LEANCLR_CODEGEN_RETURN(leanclr::fatal_on_not_implemented_error())
#else
#define LEANCLR_CODEGEN_RETURN_NOT_IMPLEMENTED_ERROR() LEANCLR_CODEGEN_RETURN(leanclr::RtErr::NotImplemented)
#endif

#define LEANCLR_CODEGEN_ABORT_WHEN_RAISE_EXCEPTION_IN_MONO_PINVOKE_CALLBACK() leanclr::fatal_on_not_implemented_error()

#define LEANCLR_CODEGEN_DECLARING_ASSIGN_OR_ABORT_ON_ERROR(retType, retVar, retExpr, methodInfo) \
    retType retVar;                                                                              \
    do                                                                                           \
    {                                                                                            \
        auto&& __result = (retExpr);                                                             \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                         \
        {                                                                                        \
            LEANCLR_CODEGEN_ABORT_WHEN_RAISE_EXCEPTION_IN_MONO_PINVOKE_CALLBACK();               \
        }                                                                                        \
        retVar = (retType)__result.unwrap();                                                     \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_VALUE() goto ___label_handle_return_value
#define LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR() goto ___label_handle_return_error

#define LEANCLR_CODEGEN_GOTO_RETURN(value)          \
    do                                              \
    {                                               \
        ___ret = decltype(___ret)(value);           \
        LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_VALUE(); \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_RETURN_ERR(err)        \
    do                                              \
    {                                               \
        ___ret_err = err;                           \
        LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR(); \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_RETURN_VOID()          \
    do                                              \
    {                                               \
        LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_VALUE(); \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_THROW_RUNTIME_ERROR(err, methodInfo, ip) \
    do                                                                \
    {                                                                 \
        ___ret_err = err;                                             \
        LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();                   \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_CHECK_NOT_NULL_OR_THROW_NULL_REFERENCE_EXCEPTION(checkVar, methodInfo, ip) \
    do                                                                                                  \
    {                                                                                                   \
        if (LEANCLR_CODEGEN_UNLIKELY(!(checkVar)))                                                      \
        {                                                                                               \
            ___ret_err = leanclr::RtErr::NullReference;                                                 \
            LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();                                                 \
        }                                                                                               \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_THROW_ON_ERROR(retExpr, methodInfo, ip) \
    do                                                               \
    {                                                                \
        auto&& __result = (retExpr);                                 \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))             \
        {                                                            \
            ___ret_err = __result.unwrap_err();                      \
            LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();              \
        }                                                            \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip) \
    do                                                                                 \
    {                                                                                  \
        auto&& __result = (retExpr);                                                   \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                               \
        {                                                                              \
            ___ret_err = __result.unwrap_err();                                        \
            LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();                                \
        }                                                                              \
        retVar = (decltype(retVar))__result.unwrap();                                  \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_AUTO_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retVar, retExpr, methodInfo, ip) \
    decltype((retExpr).unwrap()) retVar;                                                              \
    do                                                                                                \
    {                                                                                                 \
        auto&& __result = (retExpr);                                                                  \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                              \
        {                                                                                             \
            ___ret_err = __result.unwrap_err();                                                       \
            LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();                                               \
        }                                                                                             \
        retVar = __result.unwrap();                                                                   \
    } while (0)

#define LEANCLR_CODEGEN_GOTO_DECLARING_ASSIGN_OR_THROW_ON_ERROR(retType, retVar, retExpr, methodInfo, ip) \
    retType retVar;                                                                                       \
    do                                                                                                    \
    {                                                                                                     \
        auto&& __result = (retExpr);                                                                      \
        if (LEANCLR_CODEGEN_UNLIKELY(__result.is_err()))                                                  \
        {                                                                                                 \
            ___ret_err = __result.unwrap_err();                                                           \
            LEANCLR_CODEGEN_GOTO_HANDLE_RETURN_ERROR();                                                   \
        }                                                                                                 \
        retVar = (retType)__result.unwrap();                                                              \
    } while (0)

#define LEANCLR_CODEGEN_ICALL_TRY_BEGIN() \
    try                                   \
    {
#define LEANCLR_CODEGEN_ICALL_TRY_END_AND_CATCH() \
    }                                             \
    catch (leanclr::vm::AotExceptionWrapper&)     \
    {                                             \
        return leanclr::RtErr::ManagedException;  \
    }

#define LEANCLR_CODEGEN_TRY_RETURN(value) \
    LEANCLR_CODEGEN_TRY() LEANCLR_CODEGEN_RETURN(value) LEANCLR_CODEGEN_CATCH() LEANCLR_CODEGEN_FINALLY() LEANCLR_CODEGEN_ENDTRY()
#define LEANCLR_CODEGEN_TRY_RETURN_ERR(err) \
    LEANCLR_CODEGEN_TRY() LEANCLR_CODEGEN_RETURN_ERR(err) LEANCLR_CODEGEN_CATCH() LEANCLR_CODEGEN_FINALLY() LEANCLR_CODEGEN_ENDTRY()
#define LEANCLR_CODEGEN_TRY_RETURN_VOID() \
    LEANCLR_CODEGEN_TRY() LEANCLR_CODEGEN_RETURN_VOID() LEANCLR_CODEGEN_CATCH() LEANCLR_CODEGEN_FINALLY() LEANCLR_CODEGEN_ENDTRY()

namespace leanclr
{
namespace interp
{
class MachineState;
}

namespace codegen
{
#if LEANCLR_DIAG_METHODS
// Compile-time idle specialization. No ticket, session lookup or exit work.
struct InactiveAotScope
{
    InactiveAotScope(const diagnostics::Body&, const metadata::RtMethodInfo*) noexcept
    {
    }

    void success() const noexcept
    {
    }

    void site(uint32_t) const noexcept
    {
    }
};
#endif

// Runtime API bindings know the managed signature and the native function
// declaration. Convert argument values instead of calling a native function
// through a function pointer manufactured from the managed signature.
template <class Native, class Managed>
inline Native adapt_runtime_argument(Managed value) noexcept
{
    if constexpr (std::is_convertible_v<Managed, Native>)
    {
        return static_cast<Native>(value);
    }
    else if constexpr (std::is_pointer_v<Native> && std::is_pointer_v<Managed>)
    {
        // Pointer-to-pointer parameters can differ in nested qualification.
        // Erase object type only at this catalogued native ABI boundary.
        if constexpr (std::is_function_v<std::remove_pointer_t<Managed>>)
            return reinterpret_cast<Native>(value);
        else
            return static_cast<Native>(const_cast<void*>(static_cast<const volatile void*>(value)));
    }
    else if constexpr ((std::is_pointer_v<Native> && std::is_integral_v<Managed>) || (std::is_integral_v<Native> && std::is_pointer_v<Managed>))
    {
        static_assert(sizeof(Native) == sizeof(Managed), "Runtime API integer must be pointer-sized");
        return reinterpret_cast<Native>(value);
    }
    else if constexpr ((std::is_integral_v<Native> || std::is_enum_v<Native>) && (std::is_integral_v<Managed> || std::is_enum_v<Managed>))
    {
        return static_cast<Native>(value);
    }
    else
    {
        static_assert(sizeof(Native) == sizeof(Managed) && std::is_trivially_copyable_v<Native> && std::is_trivially_copyable_v<Managed>,
                      "Runtime API value layout must match the managed signature");
        Native target{};
        std::memcpy(&target, &value, sizeof(target));
        return target;
    }
}

// A native runtime handle can be returned as a pointer or a pointer-sized integer.
// Only generated runtime API bindings may adapt it to a managed aggregate.
template <class Managed, class Native>
inline RtResult<Managed> adapt_runtime_result(RtResult<Native> result)
{
    if constexpr (std::is_aggregate_v<Managed> && std::is_standard_layout_v<Managed> && (std::is_pointer_v<Native> || std::is_integral_v<Native>) &&
                  sizeof(Managed) == sizeof(void*) && sizeof(Native) == sizeof(void*) && !std::is_constructible_v<Managed, Native>)
    {
        if (result.is_err())
            return result.unwrap_err();
        return RtResult<Managed>::Ok(adapt_runtime_argument<Managed>(result.unwrap()));
    }
    else
        return result.template cast<Managed>();
}

// Both direct calls and generated method bodies expect the managed result protocol.
template <class T>
inline constexpr bool is_runtime_result = std::is_same_v<T, RtResultVoid>;

template <class T>
inline constexpr bool is_runtime_result<RtResult<T>> = true;

template <class Result, class... Native, class... Managed>
inline auto invoke_runtime_api(Result (*function)(Native...), Managed... args)
{
    static_assert(sizeof...(Native) == sizeof...(Managed), "Runtime API argument count must match the managed signature");
    if constexpr (std::is_void_v<Result>)
    {
        function(adapt_runtime_argument<Native>(args)...);
        return RtResultVoid(Unit{});
    }
    else if constexpr (is_runtime_result<Result>)
    {
        return function(adapt_runtime_argument<Native>(args)...);
    }
    else
    {
        return RtResult<Result>::Ok(function(adapt_runtime_argument<Native>(args)...));
    }
}

#if LEANCLR_GC_MARK_SWEEP || LEANCLR_GC_ZERO_GC
// Dispatch uses canonical managed argument types. Convert arguments in a
// typed thunk, never by calling through an incompatible function pointer.
template <auto F, typename Canonical, typename Exact = decltype(F)>
struct DispatchEntry;

template <auto F, typename R, typename... A, typename... B>
struct DispatchEntry<F, R (*)(A...) noexcept, R (*)(B...) noexcept>
{
    static R invoke(A... args) noexcept
    {
        return F((B)args...);
    }

    static constexpr auto pointer() noexcept
    {
        if constexpr (std::is_same_v<R (*)(A...) noexcept, decltype(F)>)
            return F;
        else
            return &invoke;
    }
};

struct AotRootRange
{
    const void* address;
    size_t size;
    bool indirect = false;

    template <typename T>
    static AotRootRange from(const T& value)
    {
        return {&value, sizeof(T)};
    }

    template <typename T>
    static AotRootRange target(const void* pointer_address)
    {
        return {pointer_address, sizeof(T), true};
    }
};

struct AotRootScopeNoop
{
    void assign(std::initializer_list<AotRootRange>)
    {
    }
};

class AotRootScope
{
    AotRootScope* previous;
    uintptr_t* buffer;
    size_t capacity;
    const AotRootRange* stable_ranges;
    size_t stable_range_count;
    size_t count = 0;
#if defined(LEANCLR_EXECUTION_FULL)
    friend class interp::MachineState;
    static thread_local AotRootScope* current;
#else
    static AotRootScope* current;
#endif
    static void scan_chain(const AotRootScope* head, gc::GcVisitObjectRoot visit, void* userdata);

  public:
    AotRootScope(uintptr_t* buffer, size_t capacity, const AotRootRange* stable_ranges, size_t stable_range_count)
        : previous(current), buffer(buffer), capacity(capacity), stable_ranges(stable_ranges), stable_range_count(stable_range_count)
    {
        current = this;
    }

    ~AotRootScope()
    {
        current = previous;
    }

    AotRootScope(const AotRootScope&) = delete;
    AotRootScope& operator=(const AotRootScope&) = delete;

    void assign(std::initializer_list<AotRootRange> ranges)
    {
        count = 0;
        for (const auto& range : ranges)
        {
            const size_t slots = (range.size + sizeof(uintptr_t) - 1) / sizeof(uintptr_t);
            assert(slots <= capacity - count);
            if (slots != 0)
            {
                buffer[count + slots - 1] = 0;
                std::memcpy(buffer + count, range.address, range.size);
                count += slots;
            }
        }
    }

    static void visit_roots(gc::GcVisitObjectRoot visit, void* userdata);
};
#endif

RtResult<intptr_t> get_runtime_type_handle(const metadata::RtClass* klass) noexcept;

struct AotResolvedMethod
{
    const metadata::RtMethodInfo* method = nullptr;
    RtErr error = RtErr::MissingMethod;

    RtResult<const metadata::RtMethodInfo*> result() const
    {
        if (error != RtErr::None)
            return error;
        return method;
    }
};

// Both operands have already been resolved and initialized in the caller's metadata context.
inline AotResolvedMethod resolve_value_type_override(const metadata::RtClass* receiver, const metadata::RtMethodInfo* declaration)
{
    auto target = vm::Method::get_virtual_method_impl_on_klass(receiver, declaration);
    if (target.is_err())
        return {nullptr, target.unwrap_err()};
    return {target.unwrap(), RtErr::None};
}

#if LEANCLR_BCL_CORECLR_NET10
inline AotResolvedMethod resolve_static_interface_method(metadata::RtClass* klass, const metadata::RtMethodInfo* declaration)
{
    auto resolved = vm::Method::resolve_static_interface_method(klass, declaration);
    if (resolved.is_err())
        return {nullptr, resolved.unwrap_err()};
    return {resolved.unwrap(), RtErr::None};
}
#endif

template <typename T>
static T select_arch(T v32, T v64)
{
#if LEANCLR_ARCH_64BIT
    return v64;
#else
    return v32;
#endif
}

using vm::RT_OBJECT_HEADER_SIZE;

inline metadata::RtModuleDef* get_module(const char* module_name)
{
    return metadata::RtModuleDef::find_module(module_name);
}

#define LEANCLR_CODEGEN_NEWOBJ(klass, managed_method) LEANCLR_NEWOBJ(klass, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#define LEANCLR_CODEGEN_BOX_OBJECT(klass, value, managed_method) \
    LEANCLR_BOX_OBJECT(klass, value, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))

#define LEANCLR_CODEGEN_NEW_EMPTY_SZARRAY_BY_ELE_KLASS(arr_klass, managed_method) \
    LEANCLR_NEW_EMPTY_SZARRAY_BY_ELE_KLASS(arr_klass, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#define LEANCLR_CODEGEN_NEW_SZARRAY_FROM_ARRAY_KLASS(arr_klass, length, managed_method) \
    LEANCLR_NEW_SZARRAY_FROM_ARRAY_KLASS(arr_klass, length, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#define LEANCLR_CODEGEN_NEW_SZARRAY_FROM_ELE_KLASS(ele_class, length, managed_method) \
    LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS(ele_class, length, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#define LEANCLR_CODEGEN_NEW_MDARRAY_FROM_ARRAY_KLASS(arr_klass, lengths, lower_bounds, managed_method) \
    LEANCLR_NEW_MDARRAY_FROM_ARRAY_KLASS(arr_klass, lengths, lower_bounds, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#define LEANCLR_CODEGEN_NEW_MDARRAY_FROM_ELE_KLASS(ele_klass, rank, lengths, lower_bounds, managed_method) \
    LEANCLR_NEW_MDARRAY_FROM_ELE_KLASS(ele_klass, rank, lengths, lower_bounds, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))

#if LEANCLR_GC_DEBUG
#define LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ele_class, length, cache, managed_method) \
    ::leanclr::vm::Array::__new_szarray_cached(ele_class, length, cache, ::leanclr::gc::GcAllocSite::make_codegen(__FILE__, __LINE__, managed_method))
#else
#define LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ele_class, length, cache, managed_method) ::leanclr::vm::Array::__new_szarray_cached(ele_class, length, cache)
#endif

void* resolve_metadata_token(metadata::RtModuleDef* mod, uint32_t token, const metadata::RtMethodInfo* generic_method_info);
void resolve_metadata_tokens(metadata::RtModuleDef* mod, const uint32_t* tokens, size_t count, void** resolved_metadatas);
void resolve_generic_metadata_tokens(metadata::RtModuleDef* mod, const uint32_t* tokens, size_t count, const metadata::RtMethodInfo* generic_method_info,
                                     void** resolved_metadatas);
vm::RtString* resolve_string_literal(metadata::RtModuleDef* mod, uint32_t token);

template <typename ArgType>
void expand_argument_to_eval_stack(const ArgType arg, interp::RtStackObject* ret) noexcept
{
    *(ArgType*)ret = arg;
}

inline void expand_argument_to_eval_stack(const bool arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg ? 1 : 0;
}

inline void expand_argument_to_eval_stack(const int8_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg;
}

inline void expand_argument_to_eval_stack(const uint8_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg;
}

inline void expand_argument_to_eval_stack(const int16_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg;
}

inline void expand_argument_to_eval_stack(const uint16_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg;
}

inline void expand_argument_to_eval_stack(const int32_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = arg;
}

inline void expand_argument_to_eval_stack(const uint32_t arg, interp::RtStackObject* ret) noexcept
{
    *(int32_t*)ret = static_cast<int32_t>(arg);
}

template <typename T>
constexpr size_t get_stack_object_size_for_type()
{
    return (sizeof(T) + sizeof(interp::RtStackObject) - 1) / sizeof(interp::RtStackObject);
}

template <typename TResult>
RtResultVoid set_ret_or_return_error(const TResult& result, interp::RtStackObject* ret) noexcept
{
    if (result.is_ok())
    {
        expand_argument_to_eval_stack(result.unwrap(), ret);
        RET_VOID_OK();
    }
    else
    {
        return result.unwrap_err();
    }
}

template <typename T>
T get_eval_stack_value_as_type(const interp::RtStackObject* ret) noexcept
{
    return *(T*)ret;
}

inline bool is_cctor_not_finished(const metadata::RtClass* klass) noexcept
{
    return vm::Class::is_cctor_not_finished(klass);
}

inline RtResultVoid run_class_static_constructor(const metadata::RtClass* klass) noexcept
{
    return vm::Runtime::run_class_static_constructor(klass);
}

inline bool is_aot_method(const metadata::RtMethodInfo* method) noexcept
{
    return method->invoker_type == metadata::RtInvokerType::Aot;
}

inline bool uses_lightweight_aot_returns(const metadata::RtMethodInfo* method) noexcept
{
    return (method->aot_return_protocol & 1) != 0;
}

inline bool uses_status_out_aot_returns(const metadata::RtMethodInfo* method) noexcept
{
    return (method->aot_return_protocol & 4) != 0;
}

inline bool uses_packed_int32_aot_returns(const metadata::RtMethodInfo* method) noexcept
{
    return (method->aot_return_protocol & 2) != 0;
}

inline RtResultVoid invoke_with_run_class_static_constructor(const metadata::RtMethodInfo* method, interp::RtStackObject* arg_buff,
                                                             interp::RtStackObject* ret_buff) noexcept
{
    if (vm::Method::is_static(method) && vm::Class::is_cctor_not_finished(method->parent))
    {
        RET_ERR_ON_FAIL(vm::Runtime::run_class_static_constructor(method->parent));
    }
    return vm::Runtime::invoke_stackobject_arguments_without_run_cctor(method, arg_buff, ret_buff);
}

inline RtResultVoid invoke_without_run_class_static_constructor(const metadata::RtMethodInfo* method, interp::RtStackObject* arg_buff,
                                                                interp::RtStackObject* ret_buff) noexcept
{
    return vm::Runtime::invoke_stackobject_arguments_without_run_cctor(method, arg_buff, ret_buff);
}

inline RtResultVoid virtual_invoke_without_run_class_static_constructor(const metadata::RtMethodInfo* method, interp::RtStackObject* arg_buff,
                                                                        interp::RtStackObject* ret_buff) noexcept
{
    return vm::Runtime::virtual_invoke_stackobject_arguments_without_run_cctor(method, arg_buff, ret_buff);
}

inline RtResult<const metadata::RtMethodInfo*> get_virtual_method_impl(vm::RtObject* obj, const metadata::RtMethodInfo* virtual_method) noexcept
{
    return vm::Method::get_virtual_method_impl(obj, virtual_method);
}

inline vm::RtObject* is_inst(vm::RtObject* obj, const metadata::RtClass* klass) noexcept
{
    return vm::Object::is_inst(obj, klass);
}

// Only for concrete, non-array reference classes selected by the generator.
inline vm::RtObject* is_inst_sealed(vm::RtObject* obj, const metadata::RtClass* klass) noexcept
{
    return obj && obj->klass == klass ? obj : nullptr;
}

inline vm::RtObject* is_inst_class(vm::RtObject* obj, const metadata::RtClass* klass) noexcept
{
    if (!obj)
        return nullptr;
    if (vm::Class::has_initialized_part(obj->klass, metadata::RtClassInitPart::SuperTypes) &&
        vm::Class::has_initialized_part(klass, metadata::RtClassInitPart::SuperTypes))
        return vm::Class::has_class_parent_fast(obj->klass, klass) ? obj : nullptr;
    return vm::Object::is_inst(obj, klass);
}

inline bool is_assignable_from(const metadata::RtClass* fromClass, const metadata::RtClass* toClass) noexcept
{
    return vm::Class::is_assignable_from(fromClass, toClass);
}

inline vm::RtObject* cast_class(vm::RtObject* obj, const metadata::RtClass* klass) noexcept
{
    return vm::Object::cast_class(obj, klass);
}

inline RtResultVoid unbox_any(const vm::RtObject* obj, const metadata::RtClass* klass, void* dst, bool extend_to_stack) noexcept
{
    return vm::Object::unbox_any(obj, klass, dst, extend_to_stack);
}

// Unbox with exact type checking
inline RtResult<const void*> unbox_ex(const vm::RtObject* obj, const metadata::RtClass* unbox_class) noexcept
{
    return vm::Object::unbox_ex(obj, unbox_class);
}

inline bool is_value_type(const metadata::RtClass* klass) noexcept
{
    return vm::Class::is_value_type(klass);
}

inline int32_t get_array_length(const vm::RtArray* array) noexcept
{
    return vm::Array::get_array_length(array);
}

inline const metadata::RtClass* get_array_element_class(const vm::RtArray* array) noexcept
{
    return vm::Array::get_array_element_class(array);
}

inline bool is_array_index_out_of_range(const vm::RtArray* array, int32_t index) noexcept
{
    return vm::Array::is_out_of_range(array, index);
}

inline bool is_pointer_element_compatible_with(const metadata::RtClass* fromClass, const metadata::RtClass* toClass) noexcept
{
    return vm::Class::is_pointer_element_compatible_with(fromClass, toClass);
}

template <typename T>
inline T* get_array_element_data_start_as(vm::RtArray* array) noexcept
{
    return vm::Array::get_array_data_start_as<T>(array);
}

template <typename T>
inline T get_array_element_data_at(vm::RtArray* array, int32_t index) noexcept
{
    return vm::Array::get_array_data_at<T>(array, index);
}

template <typename T>
inline T* get_array_element_address(vm::RtArray* array, int32_t index) noexcept
{
    return vm::Array::get_array_element_address<T>(array, index);
}

template <typename T>
inline void set_array_element_data_at(vm::RtArray* array, int32_t index, T value) noexcept
{
    vm::Array::set_array_data_at<T>(array, index, value);
}

inline RtResult<int32_t> get_mdarray_global_index_from_indices(vm::RtArray* arr, int32_t* indices) noexcept
{
    return vm::Array::get_mdarray_global_index_from_indices3(arr, indices);
}

inline RtResult<vm::RtMulticastDelegate*> new_delegate(const metadata::RtClass* delelgate_type, vm::RtObject* target,
                                                       const metadata::RtMethodInfo* method) noexcept
{
    return vm::Delegate::new_delegate(delelgate_type, target, method);
}

inline RtResult<const uint8_t*> get_field_rva_data(const metadata::RtFieldInfo* field) noexcept
{
    return vm::Field::get_field_rva_data(field);
}

inline uint32_t get_field_offset_includes_object_header(const metadata::RtFieldInfo* field) noexcept
{
    return vm::Field::get_field_offset_includes_object_header_for_all_type(field);
}

inline uint32_t get_field_offset_includes_object_header_for_reference_type(const metadata::RtFieldInfo* field) noexcept
{
    return vm::Field::get_field_offset_includes_object_header_for_reference_type(field);
}

inline uint32_t get_class_instance_size_with_object_header(const metadata::RtClass* klass) noexcept
{
    return vm::Class::get_instance_size_with_object_header(klass);
}

inline uint32_t get_class_instance_size_without_object_header(const metadata::RtClass* klass) noexcept
{
    return vm::Class::get_instance_size_without_object_header(klass);
}

inline uint32_t get_class_field_count(const metadata::RtClass* klass) noexcept
{
    return klass->field_count;
}

inline uint32_t get_class_static_size(const metadata::RtClass* klass) noexcept
{
    return klass->static_size;
}

inline RtResult<vm::RtReflectionAssembly*> get_assembly_reflection_object(const metadata::RtModuleDef* mod) noexcept
{
    return vm::Reflection::get_assembly_reflection_object(mod->get_assembly());
}

inline RtResult<vm::RtReflectionMethod*> get_method_reflection_object(const metadata::RtMethodInfo* method) noexcept
{
    return vm::Reflection::get_method_reflection_object(method, method->parent);
}

template <typename Src, typename Dst>
inline int32_t cast_float_to_small_int(Src value) noexcept
{
    return interp::cast_float_to_small_int<Src, Dst>(value);
}

template <typename Src, typename Dst>
inline int32_t cast_float_to_i32(Src value) noexcept
{
    return interp::cast_float_to_i32<Src, Dst>(value);
}

template <typename Src, typename Dst>
inline int64_t cast_float_to_i64(Src value) noexcept
{
    return interp::cast_float_to_i64<Src, Dst>(value);
}

template <typename Src, typename Dst>
inline intptr_t cast_float_to_intptr(Src value) noexcept
{
    return interp::cast_float_to_intptr<Src, Dst>(value);
}

inline vm::InternalCallFunction resolve_internal_call(const char* name) noexcept
{
    return (vm::InternalCallFunction)vm::InternalCalls::get_lite_internal_call(name);
}

inline void profile_inc_call_count(const metadata::RtMethodInfo* method) noexcept
{
    profile::Profile::inc_call_count(method);
}

inline void profile_add_cost(const metadata::RtMethodInfo* method, uint32_t cost) noexcept
{
    profile::Profile::add_cost(method, cost);
}

RtErr raise_internal_call_entry_not_found_error(const char* name) noexcept;

using vm::PInvokeFunction;

inline PInvokeFunction resolve_pinvoke_function(const char* dll_name_no_ext, const char* function_name) noexcept
{
    return vm::PInvokes::get_pinvoke_function(dll_name_no_ext, function_name);
}

RtErr raise_pinvoke_entry_not_found_error(const char* dll_name_no_ext, const char* function_name) noexcept;

using utils::AnsiStringBuilder;
using utils::Utf16StringBuilder;
using utils::Utf8StringBuilder;
typedef leanclr::metadata::RtMarshalHandle RtMarshalHandle;
typedef leanclr::metadata::RtMarshalUTF8Str RtMarshalUTF8Str;
typedef leanclr::metadata::RtMarshalUTF16Str RtMarshalUTF16Str;
typedef leanclr::metadata::RtMarshalAnsiStr RtMarshalAnsiStr;

inline Utf16Char marshal_utf8_char_to_managed_char(char c) noexcept
{
    return static_cast<Utf16Char>(c);
}

inline char marshal_managed_char_to_utf8_char(Utf16Char c) noexcept
{
    return static_cast<char>(c);
}

inline Utf16Char marshal_ansi_cstr_to_managed_char(AnsiChar c) noexcept
{
    return static_cast<Utf16Char>(static_cast<unsigned char>(c));
}

inline AnsiChar marshal_managed_char_to_ansi_char(Utf16Char c) noexcept
{
    return static_cast<AnsiChar>(c);
}

inline vm::RtString* marshal_utf8_string_to_managed_string(const char* str) noexcept
{
    return str ? vm::String::create_string_from_utf8cstr(str) : nullptr;
}

inline RtMarshalUTF8Str marshal_managed_string_to_utf8_string(vm::RtString* str, Utf8StringBuilder& temp) noexcept
{
    if (!str)
    {
        return nullptr;
    }
    temp.append_utf16_str(vm::String::get_chars_ptr(str), static_cast<size_t>(vm::String::get_length(str)));
    return (RtMarshalUTF8Str)temp.get_mut_chars();
}

inline RtMarshalUTF8Str marshal_managed_string_to_utf8_string(vm::RtString* str) noexcept
{
    if (!str)
    {
        return nullptr;
    }
    utils::Utf8StringBuilder temp(vm::String::get_chars_ptr(str), static_cast<size_t>(vm::String::get_length(str)));
    return (RtMarshalUTF8Str)temp.dup_zero_terminated_chars();
}

inline RtMarshalUTF16Str marshal_managed_string_to_utf16_string(vm::RtString* str) noexcept
{
    if (!str)
    {
        return nullptr;
    }
    size_t length = static_cast<size_t>(vm::String::get_length(str));
    Utf16Char* result = static_cast<Utf16Char*>(alloc::GeneralAllocation::calloc(length + 1, sizeof(Utf16Char)));
    std::memcpy(result, vm::String::get_chars_ptr(str), length * sizeof(Utf16Char));
    result[length] = 0;
    return result;
}

inline vm::RtString* marshal_utf16_string_to_managed_string(const Utf16Char* str) noexcept
{
    int32_t length = utils::StringUtil::get_utf16chars_length(str);
    return vm::String::create_string_from_utf16chars(str, length);
}

RtMarshalAnsiStr marshal_managed_string_to_ansi_string(vm::RtString* str, AnsiStringBuilder& temp) noexcept;
RtMarshalAnsiStr marshal_managed_string_to_ansi_string(vm::RtString* str) noexcept;
vm::RtString* marshal_ansi_string_to_managed_string(const RtMarshalAnsiStr str) noexcept;
RtMarshalUTF8Str marshal_managed_string_builder_to_utf8_string(vm::RtObject* sb, Utf8StringBuilder& temp) noexcept;
RtMarshalUTF16Str marshal_managed_string_builder_to_utf16_string(vm::RtObject* sb) noexcept;
RtMarshalAnsiStr marshal_managed_string_builder_to_ansi_string(vm::RtObject* sb, AnsiStringBuilder& temp) noexcept;
void sync_managed_string_builder_from_utf8_buffer(vm::RtObject* sb, const Utf8Char* str) noexcept;
void sync_managed_string_builder_from_utf16_buffer(vm::RtObject* sb, const Utf16Char* str) noexcept;
void sync_managed_string_builder_from_ansi_buffer(vm::RtObject* sb, const RtMarshalAnsiStr str) noexcept;

using metadata::RtNativeMethodPointer;

inline RtResult<RtNativeMethodPointer> marshal_delegate_to_fn_ptr(vm::RtDelegate* del) noexcept
{
    return vm::Marshal::get_function_pointer_for_delegate(del);
}

inline RtResult<vm::RtDelegate*> marshal_fn_ptr_to_delegate(RtNativeMethodPointer fn_ptr, const metadata::RtTypeSig* del_typesig) noexcept
{
    if (fn_ptr == nullptr)
    {
        RET_OK(nullptr);
    }
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, vm::Class::get_class_from_typesig(del_typesig));
    return vm::Marshal::marshal_function_pointer_to_delegate(fn_ptr, klass);
}

RtMarshalHandle marshal_safe_handle_to_handle(vm::RtObject* obj) noexcept;
RtResult<vm::RtObject*> marshal_handle_to_safe_handle(RtMarshalHandle handle, const metadata::RtTypeSig* handle_typesig) noexcept;

void* marshal_managed_array_to_native_array(vm::RtArray* managed_array, size_t& native_element_count) noexcept;
RtResult<vm::RtArray*> marshal_native_array_to_managed_array(void* native_array, size_t native_element_count,
                                                             const metadata::RtTypeSig* array_param_typesig) noexcept;
void free_native_array(void* native_array) noexcept;

void marshal_managed_array_to_native_val_array(vm::RtArray* managed_array, void* native_array, size_t native_element_count) noexcept;
RtResult<vm::RtArray*> marshal_native_val_array_to_managed_array(void* native_array, size_t native_element_count,
                                                                 const metadata::RtTypeSig* array_typesig) noexcept;

} // namespace codegen
} // namespace leanclr
