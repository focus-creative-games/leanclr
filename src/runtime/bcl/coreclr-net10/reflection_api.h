#pragma once
#include "icalls/system_runtimefieldhandle.h"
#include "icalls/system_runtimemethodhandle.h"
#include "icalls/system_runtimetypehandle.h"
#include "icalls/system_runtimetype.h"
#include "icalls/system_reflection_runtimemethodinfo.h"
#include "vm/reflection.h"
#include "vm/method.h"
#include <type_traits>
#include <cstring>

namespace leanclr::icalls
{
// IRuntime*Info objects and internal handles have distinct representations.
// Decode both through the same VM path as the interpreter.
template <auto Function>
struct MethodHandleCall;

template <typename R, typename... Args, R (*Function)(const metadata::RtMethodInfo*, Args...) noexcept>
struct MethodHandleCall<Function>
{
    static R call(const void* handle, Args... args) noexcept
    {
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const metadata::RtMethodInfo*, method, vm::Reflection::get_method_info_from_handle_arg(handle));
        return Function(method, args...);
    }
};

template <auto Function>
inline auto field_handle_call(const void* handle) noexcept -> decltype(Function(nullptr))
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const metadata::RtFieldInfo*, field, vm::Reflection::get_field_info_from_handle_arg(handle));
    return Function(field);
}

template <typename T>
inline RtResult<T> method_handle_value(RtResult<const metadata::RtMethodInfo*> value) noexcept
{
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T) == sizeof(void*));
    if (value.is_err())
        RET_ERR(value.unwrap_err());
    auto* method = value.unwrap();
    T result{};
    std::memcpy(&result, &method, sizeof(result));
    RET_OK(result);
}

template <typename T, auto Function>
inline RtResult<T> canonical_method(const void* handle, const vm::RtReflectionRuntimeType* type) noexcept
{
    return method_handle_value<T>(MethodHandleCall<Function>::call(handle, type));
}

template <typename T>
inline RtResult<T> first_method(const vm::RtReflectionRuntimeType* type) noexcept
{
    return method_handle_value<T>(SystemRuntimeTypeHandle::get_first_introduced_method(type));
}

inline RtResult<vm::RtReflectionMethodBody*> method_body(const void* handle, const vm::RtReflectionRuntimeType*) noexcept
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const metadata::RtMethodInfo*, method, vm::Reflection::get_method_info_from_handle_arg(handle));
    return vm::Method::create_reflection_method_body(method);
}

inline RtResult<vm::RtObject*> invoke_reflection_method(vm::RtReflectionMethod* method, vm::RtObject* obj, int32_t, vm::RtObject*, vm::RtArray* args,
                                                        vm::RtObject*) noexcept
{
    return SystemReflectionRuntimeMethodInfo::invoke(method, obj, args);
}

inline RtResult<vm::RtArray*> runtime_generic_arguments(vm::RtReflectionRuntimeType* type) noexcept
{
    return SystemRuntimeType::get_generic_arguments_internal(type, true);
}
} // namespace leanclr::icalls
