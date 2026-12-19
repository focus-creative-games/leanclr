#include "icalls/async_api.h"
#include "icalls/typed_icall.h"
#include "managed_layouts.h"
#include "metadata/module_def.h"
#include "vm/delegate.h"
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/field.h"
#include "vm/internal_calls.h"
#include "interp/eval_stack_op.h"
#include <cstring>
#include "vm/object.h"
#include "vm/rt_array.h"
#include "vm/rt_exception.h"
#include "vm/runtime.h"
#include "gc/gc_roots.h"

namespace leanclr::vm
{
namespace
{
using Stack = interp::RtStackObject;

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

enum WorkSlot : int32_t
{
    Arguments,
    Result,
    Failure,
    WorkSlotCount,
};

struct AsyncMetadata
{
    metadata::RtClass* result_class;
    metadata::RtClass* callback_class;
    const metadata::RtFieldInfo* state;
    const metadata::RtFieldInfo* target;
    const metadata::RtFieldInfo* callback;
    const metadata::RtFieldInfo* work;
    const metadata::RtFieldInfo* ended;
    const metadata::RtMethodInfo* execute;
    const metadata::RtMethodInfo* complete;
    const metadata::RtMethodInfo* wait;
    const metadata::RtMethodInfo* queue;
};

AsyncMetadata async{};

bool is_unboxable_signature(const metadata::RtTypeSig* type)
{
    using metadata::RtElementType;
    return type->ele_type == RtElementType::Ptr || type->ele_type == RtElementType::FnPtr || type->ele_type == RtElementType::TypedByRef;
}

RtResultVoid ensure_async_metadata()
{
    if (async.queue)
        RET_VOID_OK();

    auto* corlib = metadata::RtModuleDef::get_corlib_module();
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, result,
                                            corlib->get_class_by_name("System.Runtime.Remoting.Messaging.AsyncResult", false, true));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, callback, corlib->get_class_by_name("System.Threading.WaitCallback", false, true));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, pool, corlib->get_class_by_name("System.Threading.ThreadPool", false, true));
    RET_ERR_ON_FAIL(Class::initialize_all(result));
    RET_ERR_ON_FAIL(Class::initialize_all(callback));
    RET_ERR_ON_FAIL(Class::initialize_methods(pool));
    AsyncMetadata resolved{result,
                           callback,
                           Class::get_field_for_name(result, "async_state", false),
                           Class::get_field_for_name(result, "async_delegate", false),
                           Class::get_field_for_name(result, "async_callback", false),
                           Class::get_field_for_name(result, "object_data", false),
                           Class::get_field_for_name(result, "endinvoke_called", false),
                           Class::get_method_for_name(result, "System.Threading.IThreadPoolWorkItem.ExecuteWorkItem", 0, false),
                           Class::get_method_for_name(result, "SyncProcessMessage", 1, false),
                           Class::get_method_for_name(result, "EndInvoke", 0, false),
                           Class::get_method_for_name(pool, "UnsafeQueueUserWorkItem", 2, false)};
    if (!resolved.state || !resolved.target || !resolved.callback || !resolved.work || !resolved.ended || !resolved.execute || !resolved.complete ||
        !resolved.wait || !resolved.queue)
        RET_ERR(RtErr::NotSupported);
    async = resolved;
    RET_VOID_OK();
}

RtObject*& reference_field(RtObject* object, const metadata::RtFieldInfo* field)
{
    return *reinterpret_cast<RtObject**>(reinterpret_cast<uint8_t*>(object) + Field::get_instance_field_offset_includes_object_header_for_all_type(field));
}

void set_reference_field(RtObject* object, const metadata::RtFieldInfo* field, RtObject* value)
{
    gc::GarbageCollector::write_barrier(&reference_field(object, field), value);
}

RtResult<RtObject*> execute_async_delegate(RtObject* result) noexcept
{
    if (!async.queue || !result || !reference_field(result, async.work))
        RET_ERR(RtErr::NotSupported);
    auto* work = static_cast<RtArray*>(reference_field(result, async.work));
    auto* target = reference_field(result, async.target);
    auto* arguments = static_cast<RtArray*>(Array::get_array_data_at<RtObject*>(work, Arguments));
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
        Array::set_array_data_at<RtObject*>(work, Failure, exception);
    }
    else
    {
        Array::set_array_data_at<RtObject*>(work, Result, outcome.unwrap());
    }

    // Mono's managed AsyncResult publishes completion under its monitor,
    // signals AsyncWaitHandle and invokes the user callback in that order.
    Stack completion[2]{};
    completion[0].obj = result;
    Stack output{};
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_without_run_cctor(async.complete, completion, &output));
    RET_OK(output.obj);
}
} // namespace

void register_mono_async_delegate()
{
    InternalCalls::register_internal_call("System.Runtime.Remoting.Messaging.AsyncResult::Invoke()", (vm::InternalCallFunction)&icalls::invoke_async_result,
                                          icalls::TypedICall<icalls::invoke_async_result>::run);
}

RtResultVoid Delegate::begin_invoke_delegate_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const Stack* params,
                                                     Stack* ret) noexcept
{
    end_heap();
    if (!params[0].obj)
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
    RET_ERR_ON_FAIL(ensure_async_metadata());

    const int32_t count = method->parameter_count - 2;
    auto* object_class = Class::get_corlib_types().cls_object;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtObject*, result, LEANCLR_NEWOBJ_INTERNAL(async.result_class, "Delegate.BeginInvoke"));
    Root result_root(result);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtArray*, work, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(object_class, WorkSlotCount, "Delegate.BeginInvoke"));
    set_reference_field(result, async.work, work);
    set_reference_field(result, async.target, params[0].obj);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtArray*, args, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(object_class, count, "Delegate.BeginInvoke"));
    Array::set_array_data_at<RtObject*>(work, Arguments, args);

    size_t slot = 1;
    for (int32_t i = 0; i < count; ++i)
    {
        const auto* type = method->parameters[i];
        if (is_unboxable_signature(type))
            RET_ERR(RtErr::NotSupported);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(type));
        const void* address = type->by_ref ? params[slot].cptr : params + slot;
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
        slot += method->arg_descs[i].stack_object_size;
    }
    set_reference_field(result, async.callback, params[slot].obj);
    set_reference_field(result, async.state, params[slot + 1].obj);

    // Open instance WaitCallback over AsyncResult.ExecuteWorkItem. With the
    // result as state, the BCL queues work with Mono delegate APM semantics.
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtMulticastDelegate*, callback, new_delegate(async.callback_class, nullptr, async.execute));
    Stack queue_args[2]{}, queued{};
    queue_args[0].ptr = callback;
    queue_args[1].obj = result;
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_with_run_cctor(async.queue, queue_args, &queued));
    if (!queued.i32)
        RET_ERR(RtErr::InvalidOperation);

    ret->obj = result;
    RET_VOID_OK();
}

RtResultVoid Delegate::end_invoke_delegate_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const Stack* params,
                                                   Stack* ret) noexcept
{
    end_heap();
    if (!params[0].obj)
        RET_ERR(RtErr::NullReference);
    if (!method->parameter_count)
        RET_ERR(RtErr::ExecutionEngine);
    RET_ERR_ON_FAIL(ensure_async_metadata());

    auto* result = params[method->total_arg_stack_object_size - 1].obj;
    if (!result || result->klass != async.result_class || reference_field(result, async.target) != params[0].obj)
        RET_ERR(RtErr::Argument);
    auto* work = static_cast<RtArray*>(reference_field(result, async.work));
    if (!work)
        RET_ERR(RtErr::Argument);
    uint8_t ended = 0;
    RET_ERR_ON_FAIL(Field::get_instance_value(async.ended, result, &ended));
    if (ended)
        RET_ERR(RtErr::InvalidOperation);
    ended = 1;
    RET_ERR_ON_FAIL(Field::set_instance_value(async.ended, result, &ended));

    Stack wait_arg{}, ignored{};
    wait_arg.obj = result;
    RET_ERR_ON_FAIL(Runtime::invoke_stackobject_arguments_without_run_cctor(async.wait, &wait_arg, &ignored));
    if (auto* failure = Array::get_array_data_at<RtException*>(work, Failure))
    {
        Exception::set_current_exception(failure);
        RET_ERR(RtErr::ManagedException);
    }

    auto* arguments = static_cast<RtArray*>(Array::get_array_data_at<RtObject*>(work, Arguments));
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
        auto* value = Array::get_array_data_at<RtObject*>(work, Result);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(method->return_type));
        if (Class::is_value_type(klass))
        {
            RET_ERR_ON_FAIL(Object::unbox_any(value, klass, ret, true));
        }
        else
        {
            ret->obj = value;
        }
    }
    RET_VOID_OK();
}
} // namespace leanclr::vm

namespace leanclr::icalls
{
RtResult<vm::RtObject*> invoke_async_result(vm::RtObject* result) noexcept
{
    return vm::execute_async_delegate(result);
}
} // namespace leanclr::icalls
