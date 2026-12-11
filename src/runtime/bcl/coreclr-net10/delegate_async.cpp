#include "managed_layouts.h"
#include <cstring>
#include "vm/delegate.h"
#include "vm/assembly.h"
#include "vm/class.h"
#include "vm/generic_class.h"
#include "vm/method.h"
#include "vm/object.h"
#include "vm/rt_array.h"
#include "vm/rt_exception.h"
#include "vm/runtime.h"
#include "gc/gc_roots.h"
#include "interp/eval_stack_op.h"
#include "metadata/metadata_cache.h"
#include "metadata/module_def.h"

namespace leanclr::vm
{
namespace
{
using Stack = interp::RtStackObject;

enum ResultSlot : int32_t
{
    Marker,
    Target,
    Arguments,
    Value,
    Failure,
    ResultSlotCount,
};

class Root
{
  public:
    explicit Root(RtObject* value) : object(value)
    {
        gc::GcRoots::register_slot(&object);
    }

    ~Root()
    {
        gc::GcRoots::unregister_slot(&object);
    }

    Root(const Root&) = delete;
    Root& operator=(const Root&) = delete;

    RtObject* object;
};

struct AsyncMetadata
{
    metadata::RtClass* task_class;
    const metadata::RtMethodInfo* task_ctor;
    const metadata::RtMethodInfo* task_result;
    const metadata::RtMethodInfo* wrap;
    const metadata::RtMethodInfo* unwrap;
};

AsyncMetadata async{};
RtObject* result_marker = nullptr;

bool is_unboxable_signature(const metadata::RtTypeSig* type)
{
    using metadata::RtElementType;
    return type->ele_type == RtElementType::Ptr || type->ele_type == RtElementType::FnPtr || type->ele_type == RtElementType::TypedByRef;
}

RtResultVoid ensure_async_metadata(const metadata::RtClass* packet_class)
{
    if (async.wrap)
        RET_VOID_OK();

    auto* corlib = Assembly::get_corlib()->mod;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, task_def, corlib->get_class_by_name("System.Threading.Tasks.Task`1", false, true));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, apm, corlib->get_class_by_name("System.Threading.Tasks.TaskToAsyncResult", false, true));
    const metadata::RtTypeSig* generic_args[] = {packet_class->by_val};
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const metadata::RtGenericInst*, args, metadata::MetadataCache::get_pooled_generic_inst(generic_args, 1));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, task, GenericClass::get_class(Class::get_type_def_gid(task_def), args));
    RET_ERR_ON_FAIL(Class::initialize_all(task));
    RET_ERR_ON_FAIL(Class::initialize_methods(apm));
    AsyncMetadata resolved{task, Method::find_matched_method_in_class_by_name_and_signature(task, ".ctor", generic_args, 1),
                           Class::get_method_for_name(task, "get_Result", 0, false), Class::get_method_for_name(apm, "Begin", 3, false), nullptr};
    for (size_t i = 0; i < apm->method_count; ++i)
    {
        const auto* method = apm->methods[i];
        if (method->parameter_count == 1 && !method->generic_container && !std::strcmp(method->name, "Unwrap"))
        {
            resolved.unwrap = method;
            break;
        }
    }
    if (!resolved.task_ctor || !resolved.task_result || !resolved.wrap || !resolved.unwrap)
        RET_ERR(RtErr::NotSupported);

    UNWRAP_OR_RET_ERR_ON_FAIL(result_marker, LEANCLR_NEWOBJ_INTERNAL(Class::get_corlib_types().cls_object, "Delegate.BeginInvoke"));
    gc::GcRoots::register_slot(&result_marker);
    async = resolved;
    RET_VOID_OK();
}

RtResultVoid capture_arguments(const metadata::RtMethodInfo* method, const Stack* params, RtArray* packet, size_t& callback_slot)
{
    const int32_t count = method->parameter_count - 2;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtArray*, args,
                                            LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(Class::get_corlib_types().cls_object, count, "Delegate.BeginInvoke"));
    Array::set_array_data_at<RtObject*>(packet, Arguments, args);
    callback_slot = 1;
    for (int32_t i = 0; i < count; ++i)
    {
        const auto* type = method->parameters[i];
        if (is_unboxable_signature(type))
            RET_ERR(RtErr::NotSupported);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(type));
        const void* address = type->by_ref ? params[callback_slot].cptr : params + callback_slot;
        if (!address)
            RET_ERR(RtErr::NullReference);
        RtObject* value;
        if (Class::is_value_type(klass))
        {
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, byref_like, Class::is_by_ref_like(klass));
            if (byref_like)
                RET_ERR(RtErr::NotSupported);
            UNWRAP_OR_RET_ERR_ON_FAIL(value, LEANCLR_BOX_OBJECT_INTERNAL(klass, address, "Delegate.BeginInvoke"));
        }
        else
        {
            std::memcpy(&value, address, sizeof(value));
        }
        Array::set_array_data_at<RtObject*>(args, i, value);
        callback_slot += method->arg_descs[i].stack_object_size;
    }
    RET_VOID_OK();
}

RtResultVoid run_delegate(RtArray* packet, RtObject* target)
{
    auto* arguments = static_cast<RtArray*>(Array::get_array_data_at<RtObject*>(packet, Arguments));
    const auto* invoke = Class::get_method_for_name(target->klass, "Invoke", Array::get_array_length(arguments), false);
    if (!invoke)
        RET_ERR(RtErr::ExecutionEngine);

    auto outcome = Runtime::invoke_array_arguments_with_run_cctor(invoke, target, arguments);
    if (outcome.is_err())
    {
        auto* exception = Exception::get_and_clear_current_exception();
        if (!exception)
        {
            exception = Exception::raise_error_as_exception(outcome.unwrap_err(), nullptr, nullptr);
            Exception::get_and_clear_current_exception();
        }
        Array::set_array_data_at<RtObject*>(packet, Failure, exception);
    }
    else
    {
        Array::set_array_data_at<RtObject*>(packet, Value, outcome.unwrap());
    }
    RET_VOID_OK();
}
} // namespace

RtResultVoid Delegate::begin_invoke_delegate_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const Stack* params,
                                                     Stack* ret) noexcept
{
    auto* target = params[0].obj;
    if (!target)
        RET_ERR(RtErr::NullReference);
    if (method->parameter_count < 2)
        RET_ERR(RtErr::ExecutionEngine);
    if (method->return_type->by_ref || is_unboxable_signature(method->return_type))
        RET_ERR(RtErr::NotSupported);
    if (!method->return_type->is_void())
    {
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(method->return_type));
        if (Class::is_value_type(klass))
        {
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(bool, byref_like, Class::is_by_ref_like(klass));
            if (byref_like)
                RET_ERR(RtErr::NotSupported);
        }
    }

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(
        RtArray*, packet, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(Class::get_corlib_types().cls_object, ResultSlotCount, "Delegate.BeginInvoke"));
    Root packet_root(packet);
    RET_ERR_ON_FAIL(ensure_async_metadata(packet->klass));
    Array::set_array_data_at<RtObject*>(packet, Marker, result_marker);
    Array::set_array_data_at<RtObject*>(packet, Target, target);

    size_t callback_slot = 0;
    RET_ERR_ON_FAIL(capture_arguments(method, params, packet, callback_slot));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtObject*, task, LEANCLR_NEWOBJ_INTERNAL(async.task_class, "Delegate.BeginInvoke"));
    Root task_root(task);
    RET_ERR_ON_FAIL(run_delegate(packet, target));

    Stack ctor_args[2]{};
    ctor_args[0].obj = task;
    ctor_args[1].obj = packet;
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_without_run_cctor(async.task_ctor, ctor_args, nullptr));
    // Complete before wrapping so the managed adapter publishes the caller's
    // state and invokes the callback on the single managed execution thread.
    Stack wrap_args[3]{};
    wrap_args[0].obj = task;
    wrap_args[1].obj = params[callback_slot].obj;
    wrap_args[2].obj = params[callback_slot + 1].obj;
    return Runtime::invoke_stackobject_arguments_with_run_cctor(async.wrap, wrap_args, ret);
}

RtResultVoid Delegate::end_invoke_delegate_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const Stack* params,
                                                   Stack* ret) noexcept
{
    auto* target = params[0].obj;
    if (!target)
        RET_ERR(RtErr::NullReference);
    if (!method->parameter_count)
        RET_ERR(RtErr::ExecutionEngine);
    if (!async.wrap)
        RET_ERR(RtErr::Argument);

    Stack wrapped{}, task{}, payload{};
    wrapped.obj = params[method->total_arg_stack_object_size - 1].obj;
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_with_run_cctor(async.unwrap, &wrapped, &task));
    if (!task.obj || task.obj->klass != async.task_class)
        RET_ERR(RtErr::Argument);
    Root task_root(task.obj);
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_without_run_cctor(async.task_result, &task, &payload));
    auto* packet = static_cast<RtArray*>(payload.obj);
    if (!packet || Array::get_array_length(packet) != ResultSlotCount || Array::get_array_data_at<RtObject*>(packet, Marker) != result_marker ||
        Array::get_array_data_at<RtObject*>(packet, Target) != target)
        RET_ERR(RtErr::Argument);
    auto* arguments = static_cast<RtArray*>(Array::get_array_data_at<RtObject*>(packet, Arguments));
    if (!arguments)
        RET_ERR(RtErr::InvalidOperation);
    Root args_root(arguments);
    Array::set_array_data_at<RtObject*>(packet, Arguments, nullptr);

    if (auto* failure = Array::get_array_data_at<RtException*>(packet, Failure))
    {
        Array::set_array_data_at<RtObject*>(packet, Failure, nullptr);
        Exception::set_current_exception(failure);
        RET_ERR(RtErr::ManagedException);
    }
    const int32_t count = Array::get_array_length(arguments);
    const auto* invoke = Class::get_method_for_name(method->parent, "Invoke", count, false);
    if (!invoke)
        RET_ERR(RtErr::ExecutionEngine);
    size_t slot = 1;
    for (int32_t i = 0; i < count; ++i)
    {
        const auto* type = invoke->parameters[i];
        if (!type->by_ref)
            continue;
        void* address = params[slot++].ptr;
        if (!address)
            RET_ERR(RtErr::NullReference);
        auto* value = Array::get_array_data_at<RtObject*>(arguments, i);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(type));
        if (Class::is_value_type(klass))
        {
            RET_ERR_ON_FAIL(Object::unbox_any(value, klass, address, false));
        }
        else
        {
            gc::GarbageCollector::write_barrier(static_cast<RtObject**>(address), value);
        }
    }
    if (!method->return_type->is_void())
    {
        auto* value = Array::get_array_data_at<RtObject*>(packet, Value);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(method->return_type));
        if (Class::is_value_type(klass))
        {
            RET_ERR_ON_FAIL(Object::unbox_any(value, klass, ret, true));
        }
        else
        {
            ret->obj = value;
        }
        Array::set_array_data_at<RtObject*>(packet, Value, nullptr);
    }
    RET_VOID_OK();
}
} // namespace leanclr::vm
