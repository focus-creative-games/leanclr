#include "runtime.h"
#include "execution.h"
#include <cstring>
#include "utils/scope_guard.h"
#include "host/services.h"
#include "bcl/adapter.h"

#include "intrinsics.h"
#include "internal_calls.h"
#include "pinvoke.h"

#include "class.h"
#include "assembly.h"
#include "rt_string.h"
#include "rt_array.h"
#include "array_class.h"
#include "rt_exception.h"
#include "delegate.h"
#include "rt_thread.h"
#include "appdomain.h"
#include "method.h"
#include "object.h"
#include "environment.h"
#include "settings.h"
#include "gc.h"
#include "field.h"
#include "gc/garbage_collector.h"

#include "metadata/metadata_cache.h"
#include "metadata/module_def.h"
#include "metadata/aot_module.h"
#include "diagnostics/recorder.h"
#include "alloc/general_allocation.h"
#include "alloc/scoped_buffer.h"
#include "alloc/metadata_allocation.h"
#include "interp/machine_state.h"
#include "utils/rt_vector.h"
#include "utils/hashmap.h"
#include "gc/gc_roots.h"

namespace leanclr
{
namespace vm
{

// Reflection invocations form a stack-linked root set. No per-argument root registration
// or native allocation is needed for the common small-argument case.
struct ObjectInvokeScope
{
    struct ByRef
    {
        RtObject* holder;
        RtObject* nullable_value;
        metadata::RtClass* klass;
        size_t index;
    };

    static ObjectInvokeScope*& current()
    {
        return interp::MachineState::get_global_machine_state().object_invocations;
    }

    ObjectInvokeScope* previous;
    RtObject* target;
    RtArray* parameter_array = nullptr;
    RtObject** parameters;
    size_t parameter_count;
    alloc::ScopedBuffer<ByRef, 4> byrefs;
    metadata::RtClass* return_class = nullptr;
    interp::RtStackObject* return_buffer = nullptr;
    bool return_byref = false;

    ObjectInvokeScope(RtObject* obj, RtObject** args, size_t count) : previous(current()), target(obj), parameters(args), parameter_count(count)
    {
        current() = this;
    }

    ~ObjectInvokeScope()
    {
        current() = previous;
    }

    ObjectInvokeScope(const ObjectInvokeScope&) = delete;
    ObjectInvokeScope& operator=(const ObjectInvokeScope&) = delete;

    static void visit_roots(const ObjectInvokeScope* head, gc::GcVisitObjectRoot visit, void* context)
    {
        for (auto* scope = head; scope; scope = scope->previous)
        {
#if LEANCLR_BCL_CORECLR_NET10
            auto* array_owner = gc::GarbageCollector::find_object_containing(scope->parameters);
            if (array_owner)
                visit(array_owner, context);
#endif
            if (scope->parameter_array)
                visit(scope->parameter_array, context);
            if (scope->target)
                visit(scope->target, context);
            for (size_t i = 0; i < scope->parameter_count; ++i)
                if (scope->parameters[i])
                    visit(scope->parameters[i], context);
            for (size_t i = 0; i < scope->byrefs.size(); ++i)
            {
                const auto& entry = scope->byrefs.data()[i];
                if (entry.holder)
                    visit(entry.holder, context);
                if (entry.nullable_value)
                    visit(entry.nullable_value, context);
            }
            const auto* klass = scope->return_class;
            if (!klass || !scope->return_buffer)
                continue;
            auto* data = reinterpret_cast<uint8_t*>(scope->return_buffer);
            if (scope->return_byref)
            {
                data = static_cast<uint8_t*>(scope->return_buffer->ptr);
                if (!data)
                    continue;
#if LEANCLR_BCL_CORECLR_NET10
                auto* owner = gc::GarbageCollector::find_object_containing(data);
                if (owner)
                    visit(owner, context);
#endif
            }
            if (!Class::is_value_type(klass))
            {
                auto* obj = *reinterpret_cast<RtObject**>(data);
                if (obj)
                    visit(obj, context);
            }
            else
            {
                for (size_t word = 0; word < klass->gc_bitmap_word_count; ++word)
                    for (size_t bit = 0; bit < Class::kBitsPerWord; ++bit)
                    {
                        if (!(klass->gc_bitmap[word] & (size_t(1) << bit)))
                            continue;
                        size_t offset = (word * Class::kBitsPerWord + bit) * sizeof(void*);
                        if (offset < RT_OBJECT_HEADER_SIZE)
                            continue;
                        auto* obj = *reinterpret_cast<RtObject**>(data + offset - RT_OBJECT_HEADER_SIZE);
                        if (obj)
                            visit(obj, context);
                    }
            }
        }
    }

    void copy_back()
    {
        for (size_t i = 0; i < byrefs.size(); ++i)
        {
            auto& entry = byrefs.data()[i];
            RtObject* value = entry.holder;
            if (Class::is_nullable_type(entry.klass))
            {
                auto* data = reinterpret_cast<uint8_t*>(entry.holder + 1);
                if (data[Field::get_nullable_has_value_field(entry.klass)->offset])
                {
                    auto* underlying = Class::get_nullable_underlying_class(entry.klass);
                    std::memcpy(entry.nullable_value + 1, data + Field::get_nullable_value_field(entry.klass)->offset,
                                underlying->instance_size_without_header);
                    value = entry.nullable_value;
                }
                else
                    value = nullptr;
            }
            gc::GarbageCollector::write_barrier(&parameters[entry.index], value);
        }
    }
};

// Helper structure for managing temporary buffers during method invocation
struct ScopeBufferGuard
{
    static constexpr size_t kTempArgsBufferSize = 16;
    static constexpr size_t kTempRetBufferSize = 4;

    alloc::ScopedBuffer<interp::RtStackObject, kTempArgsBufferSize> args;
    alloc::ScopedBuffer<interp::RtStackObject, kTempRetBufferSize> ret;

    struct ArgsAndRetBuffers
    {
        interp::RtStackObject* args_buffer;
        interp::RtStackObject* ret_buffer;

        ArgsAndRetBuffers(interp::RtStackObject* args_buf, interp::RtStackObject* ret_buf) : args_buffer(args_buf), ret_buffer(ret_buf)
        {
        }
    };

    RtResult<ArgsAndRetBuffers> prepare_args_and_ret_buffer(const metadata::RtMethodInfo* method)
    {
        if (!args.try_allocate_zeroed(method->total_arg_stack_object_size) || !ret.try_allocate_zeroed(method->ret_stack_object_size))
            RET_ERR(RtErr::OutOfMemory);
        RET_OK(ArgsAndRetBuffers(args.data(), ret.data()));
    }

    RtResult<ArgsAndRetBuffers> convert_params_to_temp_buffer(const metadata::RtMethodInfo* method, RtObject* obj, const void* const* params)
    {
        if (Method::get_param_count_include_this(method) == 0 && Method::is_void_return(method))
        {
            RET_OK(ArgsAndRetBuffers(nullptr, nullptr));
        }
        auto retBuffers = prepare_args_and_ret_buffer(method);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL2(ArgsAndRetBuffers, buffers, retBuffers);
        interp::RtStackObject* args_buffer = buffers.args_buffer;
        interp::RtStackObject* ret_buffer = buffers.ret_buffer;

        size_t dst_idx = 0;

        // Handle 'this' parameter for instance methods
        if (Method::is_instance(method))
        {
            RtObject* adjust_this;
            if (Class::is_value_type(method->parent))
            {
                adjust_this = obj + 1;
            }
            else
            {
                adjust_this = obj;
            }
            args_buffer[dst_idx].obj = adjust_this;
            dst_idx++;
        }

        // Handle method parameters
        for (size_t i = 0; i < Method::get_param_count_exclude_this(method); ++i)
        {
            const metadata::RtTypeSig* param_type_sig = method->parameters[i];
            const void* param = params[i];
            interp::RtStackObject& dst_arg = args_buffer[dst_idx];
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(interp::ReduceTypeAndSize, reduceTypeAndSize,
                                                    interp::InterpDefs::get_reduce_type_and_size_by_typesig(param_type_sig));
            switch (reduceTypeAndSize.reduce_type)
            {
            case metadata::RtArgOrLocOrFieldReduceType::I1:
                dst_arg.i32 = *reinterpret_cast<const int8_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::U1:
                dst_arg.i32 = *reinterpret_cast<const uint8_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::I2:
                dst_arg.i32 = *reinterpret_cast<const int16_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::U2:
                dst_arg.i32 = *reinterpret_cast<const uint16_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::I4:
            case metadata::RtArgOrLocOrFieldReduceType::R4:
                dst_arg.i32 = *reinterpret_cast<const int32_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::I8:
            case metadata::RtArgOrLocOrFieldReduceType::R8:
                dst_arg.i64 = *reinterpret_cast<const int64_t*>(param);
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::I:
            {
                if (param_type_sig->by_ref)
                {
                    dst_arg.cptr = param;
                }
                else
                {
                    dst_arg.cptr = *(const void**)(param);
                }
                dst_idx++;
                break;
            }
            case metadata::RtArgOrLocOrFieldReduceType::Ref:
                dst_arg.cptr = param;
                dst_idx++;
                break;
            case metadata::RtArgOrLocOrFieldReduceType::Other:
            {
                size_t stackObjectSize = interp::InterpDefs::get_stack_object_size_by_byte_size(reduceTypeAndSize.byte_size);
                std::memcpy(&dst_arg, param, stackObjectSize * sizeof(interp::RtStackObject));
                dst_idx += stackObjectSize;
                break;
            }
            default:
                RET_ASSERT_ERR(RtErr::ExecutionEngine);
            }
        }

        RET_OK(ArgsAndRetBuffers(args_buffer, ret_buffer));
    }

    RtResult<ArgsAndRetBuffers> convert_object_params_to_temp_buffer(const metadata::RtMethodInfo* method, RtObject* obj, RtObject** params,
                                                                     ObjectInvokeScope& roots)
    {
        if (Method::get_param_count_include_this(method) == 0 && Method::is_void_return(method))
        {
            RET_OK(ArgsAndRetBuffers(nullptr, nullptr));
        }

        auto retBuffers = prepare_args_and_ret_buffer(method);
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL2(ArgsAndRetBuffers, buffers, retBuffers);
        interp::RtStackObject* args_buffer = buffers.args_buffer;
        interp::RtStackObject* ret_buffer = buffers.ret_buffer;

        size_t dst_idx = 0;

        // Handle 'this' parameter for instance methods
        if (Method::is_instance(method))
        {
            RtObject* this_ptr;
            if (Class::is_value_type(method->parent))
            {
                this_ptr = obj + 1;
            }
            else
            {
                this_ptr = obj;
            }
            args_buffer[dst_idx].obj = this_ptr;
            dst_idx++;
        }

        size_t method_param_count = Method::get_param_count_exclude_this(method);
        if (method_param_count == 0)
        {
            RET_OK(ArgsAndRetBuffers(args_buffer, ret_buffer));
        }

        size_t byref_count = 0;
        for (size_t i = 0; i < method_param_count; ++i)
            if (method->parameters[i]->by_ref)
                ++byref_count;
        if (!roots.byrefs.try_allocate_zeroed(byref_count))
            RET_ERR(RtErr::OutOfMemory);
        size_t byref_index = 0;

        for (size_t i = 0; i < method_param_count; ++i)
        {
            const metadata::RtTypeSig* param_type_sig = method->parameters[i];
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, param_klass, Class::get_class_from_typesig(param_type_sig));
            RET_ERR_ON_FAIL(Class::initialize_all(param_klass));
            DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(interp::ReduceTypeAndSize, reduceTypeAndSize,
                                                    interp::InterpDefs::get_reduce_type_and_size_by_typesig(param_type_sig));

            RtObject* param = params[i];
            interp::RtStackObject& dst = args_buffer[dst_idx];
            dst_idx += interp::InterpDefs::get_stack_object_size_by_byte_size(reduceTypeAndSize.byte_size);

            if (param_type_sig->by_ref)
            {
                auto& entry = roots.byrefs.data()[byref_index++];
                entry.klass = param_klass;
                entry.index = i;
                if (Class::is_value_type(param_klass))
                {
                    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtObject*, holder, LEANCLR_NEWOBJ_INTERNAL(param_klass, "Runtime::byref_argument"));
                    entry.holder = holder;
                    if (param)
                        RET_ERR_ON_FAIL(Object::unbox_any(param, param_klass, holder + 1, false));
                    if (Class::is_nullable_type(param_klass))
                    {
                        auto* underlying = Class::get_nullable_underlying_class(param_klass);
                        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtObject*, value, LEANCLR_NEWOBJ_INTERNAL(underlying, "Runtime::nullable_byref_argument"));
                        entry.nullable_value = value;
                    }
                    dst.ptr = holder + 1;
                }
                else
                {
                    entry.holder = param;
                    dst.ptr = &entry.holder;
                }
            }
            else
            {
                if (Class::is_value_type(param_klass))
                {
                    if (param != nullptr)
                    {
                        RET_ERR_ON_FAIL(Object::unbox_any(param, param_klass, reinterpret_cast<uint8_t*>(&dst), true));
                    }
                }
                else
                {
                    dst.ptr = param;
                }
            }
        }

        RET_OK(ArgsAndRetBuffers(args_buffer, ret_buffer));
    }
};

// Static local function: convert return value (simplified)
static RtResult<RtObject*> convert_return_value(const metadata::RtTypeSig* return_type, interp::RtStackObject* ret_buffer)
{
    if (return_type->is_void())
    {
        RET_OK(static_cast<RtObject*>(nullptr));
    }

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, return_klass, Class::get_class_from_typesig(return_type));
    const void* value = return_type->by_ref ? ret_buffer->ptr : ret_buffer;
    if (!value)
        RET_ERR(RtErr::NullReference);
    if (Class::is_value_type(return_klass))
        return LEANCLR_BOX_OBJECT_INTERNAL(return_klass, value, "Runtime::convert_return_value");
    RET_OK(*static_cast<RtObject* const*>(value));
}

// Static local function: invoke without running static constructor
static RtResult<RtObject*> invoke_without_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, const void* const* params)
{
    ScopeBufferGuard guard;
    auto retBuffers = guard.convert_params_to_temp_buffer(method, obj, params);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL2(ScopeBufferGuard::ArgsAndRetBuffers, buffers, retBuffers);

    interp::RtStackObject* arg_buffer = buffers.args_buffer;
    interp::RtStackObject* ret_buffer = buffers.ret_buffer;

#if LEANCLR_BCL_CORECLR_NET10
    interp::MethodArgumentRoots native_roots(method, arg_buffer);
#endif
    // Invoke the method
    auto invoke_ptr = CAST_AS_NOEXCEP_INVOKE_METHOD_POINTER(method->invoke_method_ptr);
    RET_ERR_ON_FAIL(invoke_ptr(method->method_ptr, method, arg_buffer, ret_buffer));

    return convert_return_value(method->return_type, ret_buffer);
}

// Public Runtime functions implementation

namespace
{
Runtime::State runtime_state = Runtime::State::Uninitialized;
}

Runtime::State Runtime::get_state()
{
    return runtime_state;
}

template <typename Result>
static Result check_initialization_step(const char* step, Result result)
{
    if (result.is_err())
    {
        char message[256];
        std::snprintf(message, sizeof(message), "Runtime initialization failed at %s (error %u)", step, static_cast<unsigned>(result.unwrap_err()));
        host::Services::log(host::LogLevel::Error, message);
    }
    return result;
}

RtResultVoid Runtime::initialize()
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != State::Uninitialized)
        return RtErr::InvalidOperation;
    runtime_state = State::Initializing;
    auto failed = utils::make_scope_exit([]() { runtime_state = State::Failed; });
    host::Services::freeze();
    const auto memory = alloc::GeneralAllocation::get_memory_callbacks();
    if (!memory.malloc || !memory.calloc || !memory.free || !memory.realloc || !memory.aligned_malloc || !memory.aligned_free || !memory.aligned_realloc ||
        !host::Services::has_required_services())
        return RtErr::NotSupported;
    // Initialize subsystems
    alloc::MetadataAllocation::init();
    Intrinsics::initialize();
    InternalCalls::initialize();
    PInvokes::initialize();

    auto aot_modules_data = Settings::get_aot_modules_data();
    if (aot_modules_data != nullptr)
    {
        RET_ERR_ON_FAIL(metadata::AotModule::register_aot_modules(aot_modules_data));
    }

    auto internal_func_initializer = Settings::get_internal_functions_initializer();
    if (internal_func_initializer != nullptr)
    {
        internal_func_initializer();
    }

    metadata::MetadataCache::initialize();
    interp::MachineState::initialize();
    GC::initialize();

    RET_ERR_ON_FAIL(check_initialization_step("Assembly::load_corlib", Assembly::load_corlib()));
    // Protocol 3 and 6 registrations end at calli_bridge_count. Never read the new tail for them.
    if (aot_modules_data && aot_modules_data->module_count &&
        ((aot_modules_data->modules[0]->return_protocol >> 8) == 4 || (aot_modules_data->modules[0]->return_protocol >> 8) == 7) &&
        aot_modules_data->inline_corelib_mvid)
    {
        auto& image = Assembly::get_corlib()->mod->get_cli_image();
        auto row = image.read_module(1);
        const auto& heap = image.get_guid_heap();
        if (!row || !row->mvid || !heap.data || row->mvid > heap.size / 16 ||
            std::memcmp(heap.data + (row->mvid - 1) * 16, aot_modules_data->inline_corelib_mvid, 16) != 0)
            return RtErr::BadImageFormat;
    }
    RET_ERR_ON_FAIL(check_initialization_step("Class::initialize", Class::initialize()));
    RET_ERR_ON_FAIL(check_initialization_step("ArrayClass::initialize", ArrayClass::initialize()));
    RET_ERR_ON_FAIL(check_initialization_step("BCL layout validation", bcl::Adapter::validate_managed_layouts()));
    RET_ERR_ON_FAIL(check_initialization_step("String::initialize", String::initialize()));
    RET_ERR_ON_FAIL(check_initialization_step("Exception::initialize", Exception::initialize()));
    RET_ERR_ON_FAIL(check_initialization_step("Delegate::initialize", Delegate::initialize()));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtAppDomain*, defaultAppDomain,
                                            check_initialization_step("AppDomain::init_default_app_domain", AppDomain::init_default_app_domain()));
    if (!Thread::attach_current_thread(defaultAppDomain))
        return RtErr::OutOfMemory;
    RET_ERR_ON_FAIL(check_initialization_step("AppDomain::initialize_context", AppDomain::initialize_context()));

    int32_t argc;
    const char** argv;
    Settings::get_command_line_arguments(argc, argv);
    RET_ERR_ON_FAIL(check_initialization_step("Environment::init_cmdline_args", Environment::init_cmdline_args(argv, argc)));

    metadata::RtModuleDef* corlib_mod = Assembly::get_corlib()->mod;
    auto corlib_aot_module_data = corlib_mod->get_aot_module_data();
    if (corlib_aot_module_data != nullptr && corlib_aot_module_data->deferred_initializer)
    {
        corlib_aot_module_data->deferred_initializer(corlib_mod);
    }

    runtime_state = State::Running;
    failed.dismiss();
    RET_VOID_OK();
}

void Runtime::shutdown()
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    // Shutdown is terminal quiescence. Process-lifetime metadata/heap storage
    // remains owned by this runtime; unloading/reinitialization is unsupported.
    // A reentrant shutdown during startup must not invalidate the init stack.
    if (runtime_state == State::Initializing || runtime_state == State::Stopped)
        return;
#if defined(LEANCLR_EXECUTION_FULL)
    if (runtime_state == State::Running && !Thread::drain_workers())
        return;
#endif
#if LEANCLR_DIAGNOSTICS
    diagnostics::shutdown();
#endif
    Environment::shutdown();
    runtime_state = State::Stopped;
}

struct InitializerFailure
{
    RtErr error;
    RtException* exception;
};

static utils::HashMap<const metadata::RtClass*, InitializerFailure>& get_s_initializer_failures()
{
    static utils::HashMap<const metadata::RtClass*, InitializerFailure> value;
    return value;
}

void register_runtime_gc_roots()
{
    gc::GcRoots::register_visit_object_roots(
        [](gc::GcVisitObjectRoot visit, void* context)
        {
            for (auto& entry : get_s_initializer_failures())
                if (entry.second.exception)
                    visit(reinterpret_cast<RtObject*>(entry.second.exception), context);
        });
}

static RtResultVoid fail_initializer(metadata::RtClass* klass, RtErr error)
{
    RtException* original = Exception::raise_error_as_exception(error, nullptr, nullptr);
    RtException* exception = original;
    if (original != nullptr)
    {
        auto wrapped = LEANCLR_NEWOBJ_INTERNAL(Class::get_corlib_types().cls_type_initialization_exception, "Runtime::type_initializer_failure");
        if (wrapped.is_ok())
        {
            exception = reinterpret_cast<RtException*>(wrapped.unwrap());
            Exception::set_inner_exception(exception, original);
        }
        Exception::set_current_exception(exception);
        error = RtErr::ManagedException;
    }
    get_s_initializer_failures()[klass] = {error, exception};
    klass->cctor_status = metadata::RtCCtorStatus::Failed;
    RET_ERR(error);
}

#if defined(LEANCLR_EXECUTION_FULL)
namespace
{
// Links exist only while an initializer runs or a thread waits. Access is protected
// by VM admission. Following class ownership afresh avoids retaining an exited worker.
class ActiveInitializer
{
    static ActiveInitializer* first;
    static thread_local const metadata::RtClass* waiting_for;
    static std::condition_variable_any changed;

    const metadata::RtClass* klass;
    const metadata::RtClass** owner_wait = &waiting_for;
    ActiveInitializer* next = first;
    ActiveInitializer** previous = &first;
    bool has_waiters = false;

    static ActiveInitializer* find(const metadata::RtClass* type)
    {
        for (auto* entry = first; entry; entry = entry->next)
            if (entry->klass == type)
                return entry;
        return nullptr;
    }

  public:
    explicit ActiveInitializer(const metadata::RtClass* type) : klass(type)
    {
        if (next)
            next->previous = &next;
        first = this;
    }

    ~ActiveInitializer()
    {
        *previous = next;
        if (next)
            next->previous = previous;
        if (has_waiters)
            changed.notify_all();
    }

    ActiveInitializer(const ActiveInitializer&) = delete;

    static void wait(const metadata::RtClass* type)
    {
        auto* owner = find(type);
        assert(owner);
        for (auto* link = owner; link; link = find(*link->owner_wait))
            if (link->owner_wait == &waiting_for)
                return; // Recursive access or an initialization dependency cycle.
        owner->has_waiters = true;
        waiting_for = type;
        changed.wait(execution, [&] { return type->cctor_status != metadata::RtCCtorStatus::Initing; });
        waiting_for = nullptr;
    }
};

ActiveInitializer* ActiveInitializer::first = nullptr;
thread_local const metadata::RtClass* ActiveInitializer::waiting_for = nullptr;
std::condition_variable_any ActiveInitializer::changed;
} // namespace
#endif

static RtResultVoid run_initializer(const metadata::RtClass* type, bool run_module)
{
    auto* klass = const_cast<metadata::RtClass*>(type);
#if defined(LEANCLR_EXECUTION_FULL)
    if (klass->cctor_status == metadata::RtCCtorStatus::Initing)
        ActiveInitializer::wait(klass);
#endif
    if (klass->cctor_status == metadata::RtCCtorStatus::Failed)
    {
        const auto& failure = get_s_initializer_failures().at(klass);
        if (failure.exception)
            Exception::set_current_exception(failure.exception);
        RET_ERR(failure.error);
    }
    if (klass->cctor_status != metadata::RtCCtorStatus::NotInited)
        RET_VOID_OK();
    // A module initializer can access this very type. Claim ownership only after
    // the module has run and recheck the state before invoking the type initializer.
    if (run_module)
    {
        auto module = Runtime::run_module_static_constructor(klass->image);
        if (module.is_err())
        {
            // The module already cached its exception. Do not wrap it a second time.
            if (klass->cctor_status != metadata::RtCCtorStatus::Failed)
            {
                get_s_initializer_failures()[klass] = {module.unwrap_err(), Exception::get_current_exception()};
                klass->cctor_status = metadata::RtCCtorStatus::Failed;
            }
            RET_ERR(module.unwrap_err());
        }
        if (klass->cctor_status != metadata::RtCCtorStatus::NotInited)
            return run_initializer(klass, false);
    }
    RET_ERR_ON_FAIL(Class::initialize_all(klass));
#if defined(LEANCLR_EXECUTION_FULL)
    ActiveInitializer initializing(klass);
#endif
    Class::set_cctor_initing(klass);
    const auto* cctor = Class::get_static_constructor(klass);
    if (cctor)
    {
        auto invoked = invoke_without_run_cctor(cctor, nullptr, nullptr);
        if (invoked.is_err())
            return fail_initializer(klass, invoked.unwrap_err());
    }
    Class::set_cctor_finished(klass);
    RET_VOID_OK();
}

RtResultVoid Runtime::run_class_static_constructor(const metadata::RtClass* klass)
{
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    return run_initializer(klass, true);
}

RtResultVoid Runtime::run_class_static_constructor_hierarchy(const metadata::RtClass* klass)
{
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(klass);
    if (klass->cctor_status == metadata::RtCCtorStatus::Initing)
        return run_initializer(klass, true);
    if (Class::is_cctor_not_finished(klass))
    {
        RET_ERR_ON_FAIL(run_class_static_constructor(klass));
    }
    const metadata::RtClass* parent_klass = klass->parent;
    if (parent_klass != nullptr && Class::is_cctor_not_finished_hierarchy(parent_klass))
    {
        RET_ERR_ON_FAIL(run_class_static_constructor_hierarchy(parent_klass));
    }
    if (klass->cctor_status == metadata::RtCCtorStatus::InitSelf)
    {
        Class::set_cctor_finished_hierarchy(const_cast<metadata::RtClass*>(klass));
    }
    RET_VOID_OK();
}

RtResult<const metadata::RtMethodInfo*> Runtime::get_module_constructor(metadata::RtModuleDef* module)
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, module_klass, module->get_global_type_def());

    if (module_klass == nullptr)
    {
        RET_OK(static_cast<const metadata::RtMethodInfo*>(nullptr));
    }

    RET_ERR_ON_FAIL(Class::initialize_all(module_klass));

    const metadata::RtMethodInfo* cctor = Class::get_static_constructor(module_klass);
    RET_OK(cctor);
}

RtResultVoid Runtime::run_module_static_constructor(metadata::RtModuleDef* module)
{
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, global, module->get_global_type_def());
    if (global != nullptr)
        RET_ERR_ON_FAIL(run_initializer(global, false));
    module->set_module_cctor_finished();
    RET_VOID_OK();
}

RtResult<RtObject*> Runtime::invoke_with_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, const void* const* params)
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(method);

    if (Method::is_static(method) && Class::is_cctor_not_finished(method->parent))
    {
        RET_ERR_ON_FAIL(run_class_static_constructor(method->parent));
    }

    return invoke_without_run_cctor(method, obj, params);
}

static RtResult<RtObject*> invoke_object_arguments_impl(const metadata::RtMethodInfo* method, RtObject* obj, RtObject** params, int32_t paramCount,
                                                        bool run_cctor, RtArray* parameter_array = nullptr)
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(method);

    if (paramCount < 0 || static_cast<size_t>(paramCount) != Method::get_param_count_exclude_this(method) || (paramCount && !params))
        RET_ERR(RtErr::Argument);
    ObjectInvokeScope roots(obj, params, static_cast<size_t>(paramCount));
    roots.parameter_array = parameter_array;
    if (run_cctor && Method::is_static(method) && Class::is_cctor_not_finished(method->parent))
        RET_ERR_ON_FAIL(Runtime::run_class_static_constructor(method->parent));

    const metadata::RtMethodInfo* actual_method = method;
    RtObject* actual_obj = obj;
    bool return_instance = Method::is_ctor(method) && obj == nullptr;

    if (return_instance)
    {
        assert(!Class::is_nullable_type(method->parent));
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(RtObject*, new_obj,
                                                LEANCLR_NEWOBJ_INTERNAL(method->parent, "Runtime::invoke_object_arguments_without_run_cctor"));
        actual_obj = new_obj;
        roots.target = new_obj;
    }

    if (Method::is_virtual(method))
    {
        if (actual_obj == nullptr)
        {
            RET_ERR(core::RtErr::NullReference);
        }
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const metadata::RtMethodInfo*, virt_method, Method::get_virtual_method_impl(actual_obj, method));
        actual_method = virt_method;
    }

    if (Method::is_instance(actual_method) && !actual_obj)
        RET_ERR(RtErr::NullReference);
    if (!actual_method->return_type->is_void())
    {
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, Class::get_class_from_typesig(actual_method->return_type));
        RET_ERR_ON_FAIL(Class::initialize_all(klass));
        roots.return_class = klass;
        roots.return_byref = actual_method->return_type->by_ref;
    }
    ScopeBufferGuard guard;
    auto retBuffers = guard.convert_object_params_to_temp_buffer(actual_method, actual_obj, params, roots);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL2(ScopeBufferGuard::ArgsAndRetBuffers, buffers, retBuffers);

    interp::RtStackObject* arg_buffer = buffers.args_buffer;
    interp::RtStackObject* ret_buffer = buffers.ret_buffer;
    roots.return_buffer = ret_buffer;

#if LEANCLR_BCL_CORECLR_NET10
    interp::MethodArgumentRoots native_roots(actual_method, arg_buffer);
#endif
    // Invoke the method
    auto invoke_ptr = CAST_AS_NOEXCEP_INVOKE_METHOD_POINTER(actual_method->invoke_method_ptr);
    RET_ERR_ON_FAIL(invoke_ptr(actual_method->method_ptr, actual_method, arg_buffer, ret_buffer));

    roots.copy_back();

    if (return_instance)
    {
        RET_OK(actual_obj);
    }
    else
    {
        return convert_return_value(actual_method->return_type, ret_buffer);
    }
}

RtResult<RtObject*> Runtime::invoke_object_arguments_without_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, RtObject** params,
                                                                       int32_t paramCount)
{
    return invoke_object_arguments_impl(method, obj, params, paramCount, false);
}

RtResult<RtObject*> Runtime::invoke_object_arguments_with_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, RtObject** params, int32_t paramCount)
{
    return invoke_object_arguments_impl(method, obj, params, paramCount, true);
}

RtResult<RtObject*> Runtime::invoke_array_arguments_without_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, RtArray* params)
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    RtObject** params_data_start;
    int32_t paramCount;
    if (params)
    {
        params_data_start = Array::get_array_data_start_as<RtObject*>(params);
        paramCount = Array::get_array_length(params);
    }
    else
    {
        params_data_start = nullptr;
        paramCount = 0;
    }
    return invoke_object_arguments_impl(method, obj, params_data_start, paramCount, false, params);
}

RtResult<RtObject*> Runtime::invoke_array_arguments_with_run_cctor(const metadata::RtMethodInfo* method, RtObject* obj, RtArray* params)
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    return invoke_object_arguments_impl(method, obj, params ? Array::get_array_data_start_as<RtObject*>(params) : nullptr,
                                        params ? Array::get_array_length(params) : 0, true, params);
}

RtResultVoid Runtime::invoke_stackobject_arguments_without_run_cctor(const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                                                     interp::RtStackObject* ret) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(method);
#if LEANCLR_BCL_CORECLR_NET10
    interp::MethodArgumentRoots native_roots(method, params);
#endif

    auto invoke_ptr = CAST_AS_NOEXCEP_INVOKE_METHOD_POINTER(method->invoke_method_ptr);
    return invoke_ptr(method->method_ptr, method, params, ret);
}

RtResultVoid Runtime::virtual_invoke_stackobject_arguments_without_run_cctor(const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                                                             interp::RtStackObject* ret) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(method);
#if LEANCLR_BCL_CORECLR_NET10
    interp::MethodArgumentRoots native_roots(method, params);
#endif

    auto invoke_ptr = CAST_AS_NOEXCEP_INVOKE_METHOD_POINTER(method->invoke_method_ptr);
    return invoke_ptr(method->virtual_method_ptr, method, params, ret);
}

RtResultVoid Runtime::invoke_stackobject_arguments_with_run_cctor(const metadata::RtMethodInfo* method, const interp::RtStackObject* params,
                                                                  interp::RtStackObject* ret) noexcept
{
#if defined(LEANCLR_EXECUTION_FULL)
    ManagedExecutionScope execution_scope;
#endif
    if (runtime_state != Runtime::State::Running && runtime_state != Runtime::State::Initializing)
        return RtErr::InvalidOperation;
    assert(method);
#if LEANCLR_BCL_CORECLR_NET10
    interp::MethodArgumentRoots native_roots(method, params);
#endif

    if (Method::is_static(method) && Class::is_cctor_not_finished(method->parent))
    {
        RET_ERR_ON_FAIL(run_class_static_constructor(method->parent));
    }

    return invoke_stackobject_arguments_without_run_cctor(method, params, ret);
}

} // namespace vm
} // namespace leanclr

void leanclr::interp::MachineState::visit_object_invocation_roots(gc::GcVisitObjectRoot visit, void* userdata) const
{
    vm::ObjectInvokeScope::visit_roots(object_invocations, visit, userdata);
}
