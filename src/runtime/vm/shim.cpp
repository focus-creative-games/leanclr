#include "host/services.h"
#include "shim.h"
#include "method.h"
#include "rt_array.h"
#include "class.h"
#include "delegate.h"
#include "internal_calls.h"
#include "intrinsics.h"
#include "pinvoke.h"
#include "const_strs.h"
#include "method.h"
#include "interp/interpreter.h"
#include "utils/string_builder.h"
#include "metadata/metadata_name.h"
#include "metadata/module_def.h"
#include "metadata/aot_module.h"

namespace leanclr
{
namespace vm
{

// Static function pointers for invokers
namespace
{

// Interpreter invoker
RtResultVoid fn_interpreter_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                    interp::RtStackObject* ret) noexcept
{
    if (method_pointer != method->method_ptr)
    {
        assert(Class::is_value_type(method->parent));
        assert(method_pointer == method->virtual_method_ptr);
        const_cast<interp::RtStackObject*>(params)[0].obj = params[0].obj + 1;
    }
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const interp::RtStackObject*, result, interp::Interpreter::execute(method, params));
    if (method->ret_stack_object_size > 0)
    {
        std::memcpy(ret, result, method->ret_stack_object_size * sizeof(interp::RtStackObject));
    }
    RET_VOID_OK();
}

// Not implemented internal call invoker
RtResultVoid fn_not_implemented_internal_call_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method,
                                                      const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "Internal call invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// Not implemented intrinsic invoker
RtResultVoid fn_not_implemented_intrinsic_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method,
                                                  const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "Intrinsic invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// PInvoke invoker (not implemented)
RtResultVoid fn_pinvoke_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "P/Invoke invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// Not implemented PInvoke invoker
RtResultVoid fn_not_implemented_pinvoke_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method,
                                                const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "P/Invoke invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// Not implemented runtime impl invoker
RtResultVoid fn_not_implemented_runtime_impl_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method,
                                                     const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "Runtime impl invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
    // Placeholder implementation
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// Not implemented generic invoker
RtResultVoid fn_not_implemented_invoker(metadata::RtManagedMethodPointer method_pointer, const metadata::RtMethodInfo* method,
                                        const interp::RtStackObject* params, interp::RtStackObject* ret) noexcept
{
#if LEANCLR_DEBUG || defined(LEANCLR_BCL_CORECLR_NET10)
    utils::Utf8StringBuilder sb;
    RET_ERR_ON_FAIL(metadata::MetadataName::append_method_full_name_without_params(sb, method, metadata::TypeNameFormat::IL));
    host::Services::logf(host::LogLevel::Error, "Not implemented invoker not implemented for method: %s token:0x%0x\n", sb.get_const_chars(), method->token);
#endif
    // Placeholder implementation
#if defined(LEANCLR_BCL_CORECLR_NET10)
    RET_ERR(RtErr::NotSupported);
#else
    RETURN_NOT_IMPLEMENTED_ERROR();
#endif
}

// Method pointer placeholder
void fn_not_implemented_method_pointer() noexcept
{
    // The interpreter invoker uses distinct marker identities to distinguish
    // boxed receivers. Identical empty functions can be folded by the linker.
    leanclr::panic("Unimplemented managed method pointer");
}

void fn_not_implemented_virtual_method_pointer() noexcept
{
    leanclr::panic("Unimplemented boxed virtual method pointer");
}

} // anonymous namespace

// Helper function to try setting up array or szarray invokers
static metadata::RtInvokeMethodPointer try_setup_array_or_szarray_invoke(const metadata::RtMethodInfo* method)
{
    const metadata::RtClass* klass = method->parent;
    const char* method_name = method->name;
    size_t param_count = method->parameter_count;

    if (Class::is_szarray_class(klass))
    {
        // Single-dimensional array methods
        if (std::strcmp(method_name, STR_CTOR) == 0)
        {
            return Array::szarray_new_invoker;
        }
        else if (std::strcmp(method_name, STR_ARRAY_GET_NZ) == 0)
        {
            assert(param_count == 1);
            return Array::szarray_get_invoker;
        }
        else if (std::strcmp(method_name, STR_ARRAY_SET_NZ) == 0)
        {
            assert(param_count == 2);
            return Array::szarray_set_invoker;
        }
        else if (std::strcmp(method_name, STR_ARRAY_ADDRESS_NZ) == 0)
        {
            assert(param_count == 1);
            return Array::szarray_address_invoker;
        }
        else
        {
            return nullptr;
        }
    }
    else
    {
        // Multi-dimensional array methods
        uint8_t rank = klass->by_val->data.array_type->rank;

        if (std::strcmp(method_name, STR_CTOR) == 0)
        {
            assert(param_count == rank || param_count == rank * 2);
            if (param_count == rank)
            {
                return Array::newmdarray_lengths_invoker;
            }
            else
            {
                return Array::newmdarray_lengths_lower_bounds_invoker;
            }
        }
        else if (std::strcmp(method_name, STR_ARRAY_GET_NZ) == 0)
        {
            assert(param_count == rank);
            return Array::mdarray_get_invoker;
        }
        else if (std::strcmp(method_name, STR_ARRAY_SET_NZ) == 0)
        {
            assert(param_count == rank + 1);
            return Array::mdarray_set_invoker;
        }
        else if (std::strcmp(method_name, STR_ARRAY_ADDRESS_NZ) == 0)
        {
            assert(param_count == rank);
            return Array::mdarray_address_invoker;
        }
        else
        {
            return nullptr;
        }
    }
}

// Get invoker for a method
static RtResult<InvokeTypeAndMethod> get_invoker(const metadata::RtMethodInfo* method, const metadata::RtAotMethodDefData* aot_data)
{
    const metadata::RtClass* klass = method->parent;

    // Check for array/szarray methods
    if (Class::is_array_or_szarray(klass))
    {
        if (auto result = try_setup_array_or_szarray_invoke(method))
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::CustomInstrinsic, result));
        }
    }

    // Determine invoker based on method implementation type
    metadata::RtMethodImplAttribute code_type = Method::get_code_type(method);

    switch (code_type)
    {
    case metadata::RtMethodImplAttribute::IlOrManaged:
    {
        // Try internal call first

        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(const InternalCallRegistry*, icall_entry, InternalCalls::get_internal_call_by_method(method));
        if (icall_entry)
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::InternalCall, icall_entry->invoker));
        }

        // Try intrinsic

        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(const IntrinsicRegistry*, intrinsic_entry, Intrinsics::get_intrinsic_by_method(method));
        if (intrinsic_entry)
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::Intrinsic, intrinsic_entry->invoker));
        }

        // Try runtime-registered P/Invoke before AOT so VM-registered P/Invokes
        // (e.g. CoreLib QCall, Kernel32, Ucrtbase, Ole32, BCrypt, Advapi32) take
        // precedence over generated AOT stubs, matching InternalCalls and Intrinsics.
        if (Method::is_pinvoke(method))
        {
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(const PInvokeRegistry*, entry, PInvokes::get_pinvoke_by_method(method));
            if (entry)
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::PInvoke, entry->invoker));
            }
        }

        if (aot_data != nullptr)
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::Aot, aot_data->invoke_method_ptr));
        }

        if (Method::is_internal_call(method))
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::InternalCall, fn_not_implemented_internal_call_invoker));
        }

        // DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(bool, is_intrinsic_method, Method::is_intrinsic(method));
        // if (is_intrinsic_method)
        // {
        //     RET_OK(InvokeTypeAndMethod(RtInvokerType::Intrinsic, fn_not_implemented_intrinsic_invoker));
        // }

        if (Method::is_pinvoke(method))
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::PInvoke, fn_not_implemented_pinvoke_invoker));
        }
        RET_OK(InvokeTypeAndMethod(RtInvokerType::Interpreter, fn_interpreter_invoker));
    }

    case metadata::RtMethodImplAttribute::Native:
        RET_OK(InvokeTypeAndMethod(RtInvokerType::NotImplemented, fn_not_implemented_invoker));

    case metadata::RtMethodImplAttribute::Optil:
        RET_OK(InvokeTypeAndMethod(RtInvokerType::NotImplemented, fn_not_implemented_invoker));

    case metadata::RtMethodImplAttribute::Runtime:
    {
        // Check if it's a delegate method
        if (Class::is_multicastdelegate_subclass(klass))
        {
            const char* method_name = method->name;

            if (std::strcmp(method_name, STR_CTOR) == 0)
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, Delegate::call_delegate_ctor_invoker));
            }
            else if (std::strcmp(method_name, STR_INVOKE) == 0)
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, Delegate::invoke_delegate_invoker));
            }
            else if (std::strcmp(method_name, STR_BEGININVOKE) == 0)
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, Delegate::begin_invoke_delegate_invoker));
            }
            else if (std::strcmp(method_name, STR_ENDINVOKE) == 0)
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, Delegate::end_invoke_delegate_invoker));
            }
            else
            {
                RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, fn_not_implemented_runtime_impl_invoker));
            }
        }
        else
        {
            RET_OK(InvokeTypeAndMethod(RtInvokerType::RuntimeImpl, fn_not_implemented_runtime_impl_invoker));
        }
    }

    default:
        RET_OK(InvokeTypeAndMethod(RtInvokerType::NotImplemented, fn_not_implemented_invoker));
    }
}

// Get method pointer (for native/unmanaged methods)
static MethodAndVirtualMethod get_method_pointer(const metadata::RtMethodInfo* method, const metadata::RtAotMethodDefData* aot_data)
{
    if (aot_data != nullptr)
    {
        return MethodAndVirtualMethod(aot_data->method_ptr, aot_data->virtual_method_ptr);
    }
    metadata::RtManagedMethodPointer method_pointer = reinterpret_cast<metadata::RtManagedMethodPointer>(fn_not_implemented_method_pointer);
    metadata::RtManagedMethodPointer virtual_method_pointer = reinterpret_cast<metadata::RtManagedMethodPointer>(
        Method::is_static(method) || !Class::is_value_type(method->parent) ? fn_not_implemented_method_pointer : fn_not_implemented_virtual_method_pointer);

    return MethodAndVirtualMethod(method_pointer, virtual_method_pointer);
}

RtResultVoid Shim::setup_method(metadata::RtMethodInfo* method)
{
    const auto binding = metadata::AotModule::find_aot_method_binding(method);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(InvokeTypeAndMethod, invoke, get_invoker(method, binding.implementation));
    const metadata::RtAotMethodDefData* effective_aot =
        invoke.invoker_type == metadata::RtInvokerType::Aot ? binding.implementation : nullptr;
    const auto pointers = get_method_pointer(method, effective_aot);
    method->invoke_method_ptr = invoke.invoker;
    method->invoker_type = invoke.invoker_type;
    method->method_ptr = pointers.method_ptr;
    method->virtual_method_ptr = pointers.virtual_method_ptr;
    method->aot_return_protocol = effective_aot != nullptr ? binding.return_protocol : 0;
    RET_VOID_OK();
}

} // namespace vm
} // namespace leanclr
