#include <cmath>
#include <limits>
#include "utils/integer_math.h"

#include "interpreter.h"
#include "il_opcodes.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include "host/services.h"
#include "diagnostics/recorder.h"
#include "vm/class.h"
#include "metadata/module_def.h"
#include "metadata/aot_module.h"
#include "transformer.h"
#include "machine_state.h"
#include "execution_helper.h"
#include "profile/profile.h"
#include "vm/object.h"
#include "vm/rt_array.h"
#include "vm/method.h"
#include "vm/calli.h"
#include "vm/runtime.h"
#include "vm/internal_calls.h"
#include "vm/intrinsics.h"
#include "vm/rt_exception.h"
#include "vm/enum.h"

namespace leanclr
{
namespace interp
{

#if defined(LEANCLR_EXECUTION_FULL)
static void classify_heap_loop(RtInterpMethodInfo& info, const metadata::RtMethodInfo* method, const metadata::RtMethodBody& body)
{
#if LEANCLR_PGO_PROFILE
    return;
#endif
    using E = metadata::RtElementType;
    if (profile::Profile::is_enabled() || info.exception_clause_count || !vm::Method::is_static(method) || method->generic_method ||
        method->generic_container || method->parameter_count > 8 || method->return_type->is_by_ref() ||
        (method->return_type->ele_type != E::I4 && method->return_type->ele_type != E::Void))
        return;
    uint8_t mask = 0;
    for (unsigned i = 0; i < method->parameter_count; ++i)
    {
        auto* t = method->parameters[i];
        if (t->is_by_ref())
            return;
        if (t->ele_type == E::Class || (t->ele_type == E::SZArray && (t->data.element_type->ele_type == E::I4 || t->data.element_type->ele_type == E::Class)))
            mask |= static_cast<uint8_t>(1u << i);
        else if (t->ele_type != E::I4)
            return;
    }
    if (!mask)
        return;
    bool loop = false, writer = false, graph = false;
    auto* end = body.code + body.code_size;
    for (auto* pc = body.code; pc < end;)
    {
        const il::OpCodeInfo* op = nullptr;
        size_t size;
        if (!il::OpCodes::try_decode_opcode_info(pc, end, op) || !il::OpCodes::try_get_opcode_size(pc, end, op, size))
            return;
        unsigned b = *pc;
        if (b >= 0x2b && b <= 0x44)
            loop |= (pc[size - 1] & 0x80) != 0;
        else if (b == 0x7b || b == 0x7d) // ldfld, stfld
        {
            uint32_t token = uint32_t(pc[1]) | (uint32_t(pc[2]) << 8) | (uint32_t(pc[3]) << 16) | (uint32_t(pc[4]) << 24);
            auto field = method->parent->image->get_field_by_token(metadata::RtToken::decode(token), {}, nullptr);
            if (field.is_err() || (field.unwrap()->flags & 0x10) || vm::Class::is_value_type(field.unwrap()->parent))
                return;
            auto* t = field.unwrap()->type_sig;
            if (t->is_by_ref())
                return;
            if (t->ele_type != E::I4)
            {
                if (b == 0x7d || (t->ele_type != E::Class && t->ele_type != E::SZArray))
                    return;
                graph = true;
            }
            writer |= b == 0x7d;
        }
        else if (b == 0x9a) // ldelem.ref
            graph = true;
        else if (b == 0x9e) // stelem.i4
            writer = true;
        else if (!(b == 0 || (b >= 2 && b <= 0x0e) || b == 0x11 || b == 0x13 || (b >= 0x14 && b <= 0x20) || b == 0x25 || b == 0x26 || b == 0x2a ||
                   (b >= 0x58 && b <= 0x5a) || (b >= 0x5f && b <= 0x66) || b == 0x69 || b == 0x8e || b == 0x94 || (b == 0xfe && pc[1] >= 1 && pc[1] <= 5)))
            return;
        pc += size;
    }
    if (loop)
    {
        info.parallel_array_arguments = mask;
        info.parallel_array_writer = writer;
        info.parallel_heap_graph = graph;
    }
}

#define TOUCH_HEAP_RECEIVER(obj)               \
    do                                         \
    {                                          \
        if (imi->parallel_heap_graph)          \
            vm::execution.touch_receiver(obj); \
    } while (0)
#define END_PARALLEL_REGION() vm::execution.end_shared()
#else
#define TOUCH_HEAP_RECEIVER(obj) ((void)0)
#define END_PARALLEL_REGION() ((void)0)
#endif

static RtResult<const RtInterpMethodInfo*> transform(const metadata::RtMethodInfo* method)
{
    const metadata::RtClass* klass = method->parent;
    metadata::RtModuleDef* mod = !vm::Class::is_array_or_szarray(klass) ? klass->image : klass->parent->image;
    auto retMethodBody = mod->read_method_body(method->token);
    RET_ERR_ON_FAIL(retMethodBody);
    auto& optMethodBody = retMethodBody.unwrap();
    if (!optMethodBody)
    {
        RET_ASSERT_ERR(RtErr::ExecutionEngine);
    }

    metadata::RtMethodBody& methodBody = optMethodBody.value();
    size_t guessSize = methodBody.code_size * 32;
    size_t pageSize = 1024;
    alloc::MemPool pool(guessSize, pageSize, utils::MemOp::align_up(guessSize, pageSize));
    Transformer transformer(mod, method, methodBody, pool);
    auto transformed = transformer.transform();
    if (transformed.is_err())
    {
        host::Services::logf(host::LogLevel::Error, "IL translation failed: %s.%s::%s token:0x%x il:%d error:%d", klass->namespaze, klass->name, method->name,
                             method->token, transformer.current_il_offset(), static_cast<int>(transformed.unwrap_err()));
        return transformed.unwrap_err();
    }
    auto result = transformer.build_interp_method_info();
#if defined(LEANCLR_EXECUTION_FULL)
    if (result.is_ok())
        classify_heap_loop(*const_cast<RtInterpMethodInfo*>(result.unwrap()), method, methodBody);
#endif
    return result;
}

RtResult<const RtInterpMethodInfo*> Interpreter::init_interpreter_method(const metadata::RtMethodInfo* method)
{
    assert(!method->interp_data);
    RET_ERR_ON_FAIL(vm::Class::initialize_all(const_cast<metadata::RtClass*>(method->parent)));
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(const RtInterpMethodInfo*, interp_method, transform(method));
    const_cast<metadata::RtMethodInfo*>(method)->interp_data = interp_method;
    RET_OK(interp_method);
}

#define MAKE_INTERP_CALL_SITE() ::leanclr::gc::GcAllocSite::make_interp(frame->method, static_cast<uint32_t>(ip - imi->codes))

#define LEANCLR_NEWOBJ_INTERP(klass) LEANCLR_NEWOBJ(klass, MAKE_INTERP_CALL_SITE())

#define LEANCLR_BOX_OBJECT_INTERP(klass, value) LEANCLR_BOX_OBJECT(klass, value, MAKE_INTERP_CALL_SITE())

#define LEANCLR_NEW_EMPTY_SZARRAY_BY_ELE_KLASS_INTERP(arr_klass) LEANCLR_NEW_EMPTY_SZARRAY_BY_ELE_KLASS(arr_klass, MAKE_INTERP_CALL_SITE())
#define LEANCLR_NEW_SZARRAY_FROM_ARRAY_KLASS_INTERP(arr_klass, length) LEANCLR_NEW_SZARRAY_FROM_ARRAY_KLASS(arr_klass, length, MAKE_INTERP_CALL_SITE())
#define LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERP(ele_class, length) LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS(ele_class, length, MAKE_INTERP_CALL_SITE())
#define LEANCLR_NEW_MDARRAY_FROM_ARRAY_KLASS_INTERP(arr_klass, lengths, lower_bounds) \
    LEANCLR_NEW_MDARRAY_FROM_ARRAY_KLASS(arr_klass, lengths, lower_bounds, MAKE_INTERP_CALL_SITE())
#define LEANCLR_NEW_MDARRAY_FROM_ELE_KLASS_INTERP(ele_klass, rank, lengths, lower_bounds) \
    LEANCLR_NEW_MDARRAY_FROM_ELE_KLASS(ele_klass, rank, lengths, lower_bounds, MAKE_INTERP_CALL_SITE())

template <typename T>
inline T get_stack_value_at(RtStackObject* base, size_t index)
{
    RtStackObject* obj = base + index;
    return utils::MemOp::load_native(reinterpret_cast<T*>(obj));
}

template <typename T>
inline void set_stack_value_at(RtStackObject* base, size_t index, T value)
{
    RtStackObject* obj = base + index;
    utils::MemOp::store_native(reinterpret_cast<T*>(obj), value);
}

template <typename T>
inline T* get_ptr_stack_value_at(RtStackObject* base, size_t index)
{
    RtStackObject* obj = base + index;
    return reinterpret_cast<T*>(obj);
}

template <typename T>
inline T get_ind_stack_value_at(RtStackObject* base, size_t index)
{
    RtStackObject* obj = base + index;
    return utils::MemOp::load_native(reinterpret_cast<T*>(obj->ptr));
}

template <typename T>
inline void set_ind_stack_value_at(RtStackObject* base, size_t index, T value)
{
    RtStackObject* obj = base + index;
    utils::MemOp::store_native(reinterpret_cast<T*>(obj->ptr), value);
}

template <typename T>
inline T* get_resolved_data(const RtInterpMethodInfo* imi, size_t index)
{
    return (T*)imi->resolved_datas[index];
}

ExceptionFlow* peek_top_exception_flow()
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    return &flows.back();
}

void push_throw_flow(vm::RtException* ex, InterpFrame* frame, const void* ip)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    ExceptionFlow flow;
    flow.throw_flow = true;
    auto& data = flow.throw_data;
    data.ex = ex;
    data.frame = frame;
    data.ip = ip;
    data.next_search_clause_idx = 0;
    data.cur_clause = nullptr;
    data.handled = false;
    flows.push_back(flow);
}

void pop_throw_flow(vm::RtException* ex, InterpFrame* frame)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow& flow = flows.back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(data.ex == ex);
    assert(data.frame == frame);
    flows.pop_back();
}

void pop_leave_flow(InterpFrame* frame)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow& flow = flows.back();
    assert(!flow.throw_flow);
    auto& data = flow.leave_data;
    assert(data.frame == frame);
    flows.pop_back();
}

void pop_outscope_flows(const RtInterpMethodInfo* imi, InterpFrame* frame, const void* ip)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    uint32_t ip_offset = static_cast<uint32_t>((const uint8_t*)ip - imi->codes);
    while (!flows.empty())
    {
        ExceptionFlow& flow = flows.back();
        if (flow.throw_flow)
        {
            auto& data = flow.throw_data;
            assert(data.cur_clause);
            if (data.frame != frame)
            {
                break;
            }
            if (data.cur_clause->is_in_handler_block(ip_offset))
            {
                break;
            }
        }
        else
        {
            auto& data = flow.leave_data;
            assert(data.cur_finally_clause);
            if (data.frame != frame)
            {
                break;
            }
            if (data.cur_finally_clause->is_in_handler_block(ip_offset))
            {
                break;
            }
        }
        flows.pop_back();
    }
}

void pop_all_flow_of_cur_frame_exclude_last(InterpFrame* frame)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    while (!flows.empty())
    {
        ExceptionFlow& flow = flows.back();
        if (flow.throw_flow)
        {
            auto& data = flow.throw_data;
            if (data.frame != frame)
            {
                break;
            }
        }
        else
        {
            auto& data = flow.leave_data;
            assert(data.cur_finally_clause);
            if (data.frame != frame)
            {
                break;
            }
        }
        flows.pop_back();
    }
}

void setup_filter_checker(const RtInterpExceptionClause* clause)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow& flow = flows.back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(!data.handled);
    data.cur_clause = clause;
}

void setup_filter_handler(const RtInterpMethodInfo* imi, InterpFrame* frame, const void* handler_start_ip)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow flow = flows.back();
    flows.pop_back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(!data.handled);
    assert(data.cur_clause);
    assert(imi->codes + data.cur_clause->handler_begin_offset == handler_start_ip);

    ExceptionFlow new_flow = {};
    new_flow.throw_flow = true;
    auto& new_data = new_flow.throw_data;
    new_data.ex = data.ex;
    new_data.frame = data.frame;
    new_data.ip = data.ip;
    new_data.next_search_clause_idx = data.next_search_clause_idx;
    new_data.cur_clause = data.cur_clause;
    new_data.handled = true;
    pop_outscope_flows(imi, frame, handler_start_ip);
    flows.push_back(new_flow);
}

void setup_catch_handler(const RtInterpMethodInfo* imi, InterpFrame* frame, const RtInterpExceptionClause* clause, const void* handler_start_ip)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow flow = flows.back();
    flows.pop_back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(!data.handled);
    assert(imi->codes + clause->handler_begin_offset == handler_start_ip);

    ExceptionFlow new_flow = {};
    new_flow.throw_flow = true;
    auto& new_data = new_flow.throw_data;
    new_data.ex = data.ex;
    new_data.frame = data.frame;
    new_data.ip = data.ip;
    new_data.next_search_clause_idx = data.next_search_clause_idx;
    new_data.cur_clause = clause;
    new_data.handled = true;
    pop_outscope_flows(imi, frame, handler_start_ip);
    flows.push_back(new_flow);
}

void setup_finally_or_fault_handler(const RtInterpMethodInfo* imi, const RtInterpExceptionClause* clause, const void* handler_start_ip)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow& flow = flows.back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(!data.handled);
    assert(imi->codes + clause->handler_begin_offset == handler_start_ip);
    data.cur_clause = clause;
}

void push_leave_flow(InterpFrame* frame, const void* src_ip, const void* target_ip, const RtInterpExceptionClause* clause, size_t next_search_clause_idx,
                     size_t finally_clause_count)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    ExceptionFlow flow;
    flow.throw_flow = false;
    auto& data = flow.leave_data;
    data.frame = frame;
    data.src_ip = src_ip;
    data.target_ip = target_ip;
    data.cur_finally_clause = clause;
    data.next_search_clause_idx = next_search_clause_idx;
    data.remain_finally_clause_count = finally_clause_count;
    flows.push_back(flow);
}

bool is_in_filter_check_flow(InterpFrame* frame)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    if (flows.empty())
    {
        return false;
    }
    ExceptionFlow& flow = flows.back();
    if (!flow.throw_flow)
    {
        return false;
    }
    auto& data = flow.throw_data;
    return data.frame == frame && !data.handled && data.cur_clause && data.cur_clause->flags == metadata::RtILExceptionClauseType::Filter;
}

vm::RtException* find_exception_in_enclosing_throw_flow(InterpFrame* frame, uint32_t ip_offset)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    for (size_t i = flows.size(); i > 0; --i)
    {
        ExceptionFlow& flow = flows[i - 1];
        if (flow.throw_flow)
        {
            auto& data = flow.throw_data;
            if (data.frame != frame)
            {
                return nullptr;
            }
            if (data.cur_clause && data.cur_clause->is_in_handler_block(ip_offset))
            {
                return data.ex;
            }
        }
    }
    return nullptr;
}

vm::RtException* get_exception_in_last_throw_flow(InterpFrame* frame, uint32_t ip_offset)
{
    auto& flows = MachineState::get_global_machine_state().exception_flows;
    assert(!flows.empty());
    ExceptionFlow& flow = flows.back();
    assert(flow.throw_flow);
    auto& data = flow.throw_data;
    assert(data.frame == frame);
    assert(data.cur_clause && (data.cur_clause->is_in_handler_block(ip_offset) || data.cur_clause->is_in_filter_block(ip_offset)));
    return data.ex;
}

#define RAISE_RUNTIME_ERROR(err)                                                       \
    END_PARALLEL_REGION();                                                             \
    if ((err) == RtErr::RuntimeShutdown)                                               \
        return RtErr::RuntimeShutdown;                                                 \
    if (is_in_filter_check_flow(frame))                                                \
    {                                                                                  \
        goto unwind_exception_handler;                                                 \
    }                                                                                  \
    {                                                                                  \
        vm::RtException* ex = vm::Exception::raise_error_as_exception(err, frame, ip); \
        push_throw_flow(ex, frame, ip);                                                \
        frame->save(ip);                                                               \
        goto unwind_exception_handler;                                                 \
    }

#define RAISE_RUNTIME_EXCEPTION(ex)                                            \
    END_PARALLEL_REGION();                                                     \
    if (is_in_filter_check_flow(frame))                                        \
    {                                                                          \
        goto unwind_exception_handler;                                         \
    }                                                                          \
    {                                                                          \
        vm::RtException* __ex = vm::Exception::raise_exception(ex, frame, ip); \
        push_throw_flow(__ex, frame, ip);                                      \
        frame->save(ip);                                                       \
        goto unwind_exception_handler;                                         \
    }

#define HANDLE_RAISE_RUNTIME_ERROR(type, ret, expr) \
    auto&& __##ret = (expr);                        \
    if (__##ret.is_err())                           \
    {                                               \
        RAISE_RUNTIME_ERROR(__##ret.unwrap_err());  \
    }                                               \
    type ret = __##ret.unwrap();

#define HANDLE_RAISE_RUNTIME_ERROR2(ret, expr)        \
    {                                                 \
        auto&& __temp = (expr);                       \
        if (__temp.is_err())                          \
        {                                             \
            RAISE_RUNTIME_ERROR(__temp.unwrap_err()); \
        }                                             \
        ret = __temp.unwrap();                        \
    }

#define HANDLE_RAISE_RUNTIME_ERROR_VOID(expr)         \
    {                                                 \
        auto&& __temp = (expr);                       \
        if (__temp.is_err())                          \
        {                                             \
            RAISE_RUNTIME_ERROR(__temp.unwrap_err()); \
        }                                             \
    }

#if LEANCLR_BCL_CORECLR_NET10
// Collections are synchronous in this profile. Publish the live extent before
// entering a callee; scanning the reserved maximum retains stale callee slots.
#define SAVE_GC_CALL_STACK(base, callee)                                                                                        \
    frame->gc_live_stack_size = std::min(frame->eval_stack_size, std::max<uint32_t>(imi->total_arg_and_local_stack_object_size, \
                                                                                    static_cast<uint32_t>((base) + (callee)->total_arg_stack_object_size)))

struct StaticConstructorRootScope
{
    InterpFrame* frame;
    uint32_t old_size;

    explicit StaticConstructorRootScope(InterpFrame* value) : frame(value), old_size(value->gc_live_stack_size)
    {
        frame->gc_live_stack_size = frame->eval_stack_size;
    }

    ~StaticConstructorRootScope()
    {
        frame->gc_live_stack_size = old_size;
    }
};

#define STATIC_CONSTRUCTOR_ROOT_SCOPE() StaticConstructorRootScope cctor_roots(frame)
#else
#define SAVE_GC_CALL_STACK(base, callee) ((void)0)
#define STATIC_CONSTRUCTOR_ROOT_SCOPE() ((void)0)
#endif

static inline bool branch_to(InterpFrame* frame, const uint8_t*& ip, int32_t offset)
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (offset <= 0 && vm::execution.requested())
    {
        if (vm::Thread::stopping_worker())
        {
            vm::execution.end_shared();
            return false;
        }
        // A backedge may carry references above the last call's live extent.
        StaticConstructorRootScope roots(frame);
        if (vm::Execution::shared)
            vm::execution.poll_shared();
        else if (auto* info = frame->method->interp_data; info->parallel_array_arguments && vm::Execution::owned)
        {
            const void* receivers[8];
            size_t count = 0;
            for (unsigned i = 0; i < 8; ++i)
                if (info->parallel_array_arguments & (1u << i))
                    receivers[count++] = frame->eval_stack_base[i].cptr;
            vm::execution.share(receivers, count, info->parallel_array_writer, info->parallel_heap_graph);
        }
        else
        {
            vm::NativeWaitScope yield;
        }
    }
#endif
    ip += offset;
    return true;
}

#define BRANCH_TO(offset)                  \
    do                                     \
    {                                      \
        if (!branch_to(frame, ip, offset)) \
            return RtErr::RuntimeShutdown; \
    } while (0)

#define TRY_RUN_CLASS_STATIC_CCTOR(klass)                                                      \
    {                                                                                          \
        if (vm::Class::is_cctor_not_finished(klass))                                           \
        {                                                                                      \
            STATIC_CONSTRUCTOR_ROOT_SCOPE();                                                   \
            HANDLE_RAISE_RUNTIME_ERROR_VOID(vm::Runtime::run_class_static_constructor(klass)); \
        }                                                                                      \
    }

#if LEANCLR_DIAG_METHODS
#define DIAG_SITE()                                                                                             \
    do                                                                                                          \
    {                                                                                                           \
        if (diagnostics::active)                                                                                \
            diagnostics::interp_site(static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(ir) - imi->codes)); \
    } while (0)
#define DIAG_INVOKE(method, expr) trace_invocation((method), static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(ir) - imi->codes), [&] { return (expr); })

template <class Invoke>
static RtResultVoid trace_invocation(const metadata::RtMethodInfo* method, uint32_t offset, Invoke invoke)
{
    if (!diagnostics::active)
        return invoke();
    diagnostics::interp_site(offset);
    // Ordinary managed callees create their own frames, including virtual adjust thunks.
    using Type = metadata::RtInvokerType;
    if (method && (method->invoker_type == Type::Aot || method->invoker_type == Type::AotVirtualAdjustThunk || method->invoker_type == Type::Interpreter ||
                   method->invoker_type == Type::InterpreterVirtualAdjustThunk))
        return invoke();
    static constexpr diagnostics::Body native = {"native!calli", 0, 0};
    auto ticket = diagnostics::enter_v1(method, method ? nullptr : &native, LEANCLR_DIAG_BRIDGE);
    auto result = invoke();
    diagnostics::leave_v1(ticket, result.is_err() ? LEANCLR_DIAG_ERROR : LEANCLR_DIAG_SUCCESS);
    return result;
}

#define DIAG_ENTER() run.enter(frame->method)
#define DIAG_LEAVE() run.leave(LEANCLR_DIAG_SUCCESS)
#else
#define DIAG_SITE() ((void)0)
#define DIAG_INVOKE(method, expr) (expr)
#define DIAG_ENTER() ((void)0)
#define DIAG_LEAVE() ((void)0)
#endif
#define ENTER_INTERP_FRAME(_method, _frame_base_idx, _next_ip)                                                    \
    DIAG_SITE();                                                                                                  \
    frame->save(_next_ip);                                                                                        \
    HANDLE_RAISE_RUNTIME_ERROR2(frame, ms.enter_frame_from_interp(_method, eval_stack_base + (_frame_base_idx))); \
    DIAG_ENTER();                                                                                                 \
    ip = frame->ip;                                                                                               \
    goto method_start;

#define LEAVE_FRAME()                  \
    END_PARALLEL_REGION();             \
    DIAG_LEAVE();                      \
    frame = ms.leave_frame(sp, frame); \
    if (!frame)                        \
    {                                  \
        goto end_loop;                 \
    }                                  \
    ip = frame->ip;                    \
    goto method_start;

template <typename T>
T* get_static_field_address(const metadata::RtFieldInfo* field)
{
    return reinterpret_cast<T*>(vm::Field::static_data(field) + field->offset);
}

// Instructions and switch payloads are four-byte aligned; opcodes are always 16 bits.
#define LEANCLR_READ_OPCODE() (*reinterpret_cast<const uint16_t*>(ip))
#if LEANCLR_USE_COMPUTED_GOTO_DISPATCHER
#if defined(__clang__) && defined(_WIN32) && defined(__x86_64__)
// Clang can fold hundreds of handler tails into the same indirect jump.
// Give each site a distinct compiler-only input after fetching the next
// opcode. This keeps the fetch local without a fence or a runtime counter.
#define LEANCLR_SWITCH()                                      \
    {                                                         \
        const size_t next = LEANCLR_READ_OPCODE();            \
        __asm__ volatile("" : : "r"(next), "i"(__COUNTER__)); \
        goto* instruction_labels[next];                       \
    }
#else
#define LEANCLR_SWITCH() goto* instruction_labels[LEANCLR_READ_OPCODE()];
#endif
#define LEANCLR_CASE_BEGIN(code) \
    LABEL_##code:                \
    {                            \
        const auto ir = reinterpret_cast<const ll::code*>(ip);
#define LEANCLR_CASE_BEGIN_LITE(code) \
    LABEL_##code:                     \
    {
#define LEANCLR_CASE_END()                         \
    ip = reinterpret_cast<const uint8_t*>(ir + 1); \
    LEANCLR_SWITCH()                               \
    }
#define LEANCLR_CASE_END_LITE() \
    LEANCLR_SWITCH()            \
    }
#else
#define LEANCLR_SWITCH() switch (static_cast<ll::OpCodeEnum>(LEANCLR_READ_OPCODE()))
#define LEANCLR_CASE_BEGIN(code) \
    case ll::OpCodeEnum::code:   \
    {                            \
        const auto ir = reinterpret_cast<const ll::code*>(ip);
#define LEANCLR_CASE_BEGIN_LITE(code) \
    case ll::OpCodeEnum::code:        \
    {
#define LEANCLR_CASE_END()                         \
    ip = reinterpret_cast<const uint8_t*>(ir + 1); \
    continue;                                      \
    }
#define LEANCLR_CASE_END_LITE() \
    continue;                   \
    }
#endif

RtResult<const RtStackObject*> Interpreter::execute(const metadata::RtMethodInfo* method, const interp::RtStackObject* params)
{
    return execute_impl(method, params, 0, 0, RtErr::None, false);
}

RtResult<const RtStackObject*> Interpreter::resume_exception(const metadata::RtMethodInfo* method, const RtStackObject* snapshot, size_t slots,
                                                             uint32_t il_offset, RtErr error, bool explicit_throw)
{
    if (error == RtErr::None || !snapshot || !method || slots < method->total_arg_stack_object_size)
        RET_ERR(RtErr::InvalidOperation);
    return execute_impl(method, snapshot, slots, il_offset, error, explicit_throw);
}

#if LEANCLR_DIAG_METHODS
RtResult<const RtStackObject*> Interpreter::resume_profiled(const metadata::RtMethodInfo* method, const RtStackObject* snapshot, size_t slots,
                                                            uint32_t il_offset, RtErr error, bool explicit_throw, uint64_t ticket)
{
    if (error == RtErr::None || !snapshot || !method || slots < method->total_arg_stack_object_size)
        RET_ERR(RtErr::InvalidOperation);
    return execute_impl(method, snapshot, slots, il_offset, error, explicit_throw, ticket);
}
#endif
RtResult<const RtStackObject*> Interpreter::execute_impl(const metadata::RtMethodInfo* method, const RtStackObject* params, size_t snapshot_slots,
                                                         uint32_t il_offset, RtErr error, bool explicit_throw
#if LEANCLR_DIAG_METHODS
                                                         ,
                                                         uint64_t ticket
#endif
)
{
    MachineState& ms = MachineState::get_global_machine_state();
    MachineStateSavePoint sp(ms);
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL3(InterpFrame*, frame, ms.enter_frame_from_native(method, params));
#if LEANCLR_DIAG_METHODS
    diagnostics::InterpRun run;
    if (error == RtErr::None)
        run.enter(method);
#endif

#if LEANCLR_USE_COMPUTED_GOTO_DISPATCHER
#include "generated/interpreter_dispatch.inc"
#endif

    const uint8_t* ip = frame->ip;
    const RtStackObject* ret = frame->eval_stack_base;

    if (error != RtErr::None)
    {
        const auto* info = frame->method->interp_data;
        if (snapshot_slots != info->total_arg_and_local_stack_object_size)
            RET_ERR(RtErr::InvalidOperation);
        const RtInterpResumeEntry* entry = nullptr;
        for (uint32_t i = 0; i < info->exception_resume_entry_count; ++i)
            if (info->exception_resume_entries[i].il_offset == il_offset)
            {
                entry = &info->exception_resume_entries[i];
                break;
            }
        if (!entry || entry->code_offset >= info->code_size)
            RET_ERR(RtErr::InvalidOperation);
#if LEANCLR_DIAG_METHODS
        if (!diagnostics::handoff(ticket, il_offset))
            run.enter(method);
#endif
        std::memcpy(frame->eval_stack_base, params, snapshot_slots * sizeof(RtStackObject));
        ip = info->codes + entry->code_offset;
        frame->save(ip);
        vm::RtException* exception = vm::Exception::raise_error_as_exception(error, frame, ip);
        if (!exception)
            RET_ERR(RtErr::OutOfMemory);
        if (explicit_throw && error == RtErr::ManagedException)
        {
            if (!vm::Class::is_exception_sub_class(reinterpret_cast<vm::RtObject*>(exception)->klass))
                RET_ERR(RtErr::InvalidCast);
            exception = vm::Exception::raise_exception(exception, frame, ip);
        }
        push_throw_flow(exception, frame, ip);
        goto unwind_exception_handler;
    }

method_start:
{
#if defined(LEANCLR_EXECUTION_FULL)
    if (vm::execution.requested() && vm::Thread::stopping_worker())
        return RtErr::RuntimeShutdown;
#endif
    RtStackObject* const eval_stack_base = frame->eval_stack_base;
    const RtInterpMethodInfo* const imi = frame->method->interp_data;
    // loop_start:
    while (true)
    {
        LEANCLR_SWITCH()
        {
#include "interpreter_handlers.inc"
#if !LEANCLR_USE_COMPUTED_GOTO_DISPATCHER
        default:
            RAISE_RUNTIME_ERROR(RtErr::ExecutionEngine);
#endif
        }
    }
}

unwind_exception_handler:

    while (true)
    {
        RtStackObject* const eval_stack_base = frame->eval_stack_base;
        const RtInterpMethodInfo* const imi = frame->method->interp_data;
        ExceptionFlow* cur_flow = peek_top_exception_flow();
        assert(cur_flow);
        const RtInterpExceptionClause* clauses = imi->exception_clauses;
        size_t clause_count = imi->exception_clause_count;
        if (cur_flow->throw_flow)
        {
            auto& data = cur_flow->throw_data;
            vm::RtException* ex = data.ex;
            uint32_t throw_ip_offset = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(data.ip) - imi->codes);
            bool handled = false;
            for (size_t i = data.next_search_clause_idx; i < clause_count; ++i)
            {
                data.next_search_clause_idx = static_cast<size_t>(i + 1);
                const RtInterpExceptionClause* clause = &clauses[i];
                if (!clause->is_in_try_block(throw_ip_offset))
                {
                    continue;
                }

                switch (clause->flags)
                {
                case metadata::RtILExceptionClauseType::Exception:
                {
                    if (!clause->ex_klass || vm::Class::is_assignable_from(reinterpret_cast<vm::RtObject*>(ex)->klass, clause->ex_klass))
                    {
                        ip = imi->codes + clause->handler_begin_offset;
                        setup_catch_handler(imi, frame, clause, ip);
                        set_stack_value_at<vm::RtException*>(eval_stack_base, imi->total_arg_and_local_stack_object_size, ex);
                        handled = true;
                    }
                    break;
                }
                case metadata::RtILExceptionClauseType::Filter:
                {
                    ip = imi->codes + clause->filter_begin_offset;
                    setup_filter_checker(clause);
                    set_stack_value_at<vm::RtException*>(eval_stack_base, imi->total_arg_and_local_stack_object_size, ex);
                    handled = true;
                    break;
                }
                case metadata::RtILExceptionClauseType::Finally:
                case metadata::RtILExceptionClauseType::Fault:
                {
                    ip = imi->codes + clause->handler_begin_offset;
                    setup_finally_or_fault_handler(imi, clause, ip);
                    set_stack_value_at<vm::RtException*>(eval_stack_base, imi->total_arg_and_local_stack_object_size, ex);
                    handled = true;
                    break;
                }
                }
                if (handled)
                {
                    break;
                }
            }
            if (!handled)
            {
                pop_all_flow_of_cur_frame_exclude_last(frame);
#if LEANCLR_DIAG_METHODS
                run.leave(LEANCLR_DIAG_ERROR);
#endif
                frame = ms.leave_frame(sp, frame);
                if (!frame)
                {
                    vm::Exception::set_current_exception(ex);
                    RET_ERR(RtErr::ManagedException);
                }
                // ip is the return address, possibly exactly outside the try.
                // Its preceding byte belongs to the suspended call instruction.
                push_throw_flow(ex, frame, frame->ip - 1);
                // unwind to previous frame to continue searching
                continue;
            }
        }
        else
        {
            auto& data = cur_flow->leave_data;
            if (data.remain_finally_clause_count == 0)
            {
                ip = reinterpret_cast<const uint8_t*>(data.target_ip);
                pop_leave_flow(frame);
            }
            else
            {
                uint32_t src_ip_offset = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(data.src_ip) - imi->codes);
                uint32_t target_ip_offset = static_cast<uint32_t>(reinterpret_cast<const uint8_t*>(data.target_ip) - imi->codes);
                const RtInterpExceptionClause* next_finally_clause = nullptr;
                for (size_t i = data.next_search_clause_idx; i < clause_count; ++i)
                {
                    const RtInterpExceptionClause* clause = &clauses[i];
                    if (clause->try_begin_offset <= src_ip_offset && src_ip_offset < clause->try_end_offset)
                    {
                        data.next_search_clause_idx = static_cast<uint32_t>(i + 1);
                        if (clause->flags == metadata::RtILExceptionClauseType::Finally && clause->is_in_try_block(src_ip_offset) &&
                            !clause->is_in_try_block(target_ip_offset))
                        {
                            next_finally_clause = clause;
                            break;
                        }
                    }
                }
                assert(next_finally_clause);
                data.remain_finally_clause_count--;
                ip = imi->codes + next_finally_clause->handler_begin_offset;
            }
        }
        goto method_start;
    }
end_loop:
    RET_OK(ret);
}
} // namespace interp
} // namespace leanclr
