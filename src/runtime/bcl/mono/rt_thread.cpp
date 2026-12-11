#include "vm/execution.h"
#include "managed_layouts.h"
#include "interp/machine_state.h"
#include <algorithm>
#include "utils/scope_guard.h"
#include <thread>
#if defined(_WIN32)
#include <process.h>
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN_PTHREADS__)
#include <pthread.h>
#endif
#include <chrono>
#include "vm/runtime.h"
#include "metadata/module_def.h"
#include "vm/field.h"
#include "vm/rt_exception.h"
#include "vm/rt_array.h"
#include "host/services.h"

#include "vm/rt_managed_types.h"
#include "vm/rt_thread.h"
#include "vm/object.h"
#include "vm/class.h"
#include "vm/appdomain.h"
#include "alloc/general_allocation.h"
#include "gc/gc_roots.h"

namespace leanclr
{
namespace interp
{
void visit_flow_roots(gc::GcVisitObjectRoot, void*);
}

namespace icalls
{
void run_io_worker(void*);
bool io_selector_idle();
void stop_io_selector();
unsigned io_selector_workers();
} // namespace icalls

namespace vm
{
static RtThread* main_thread = nullptr;
static int32_t get_next_thread_id();

void visit_monitor_roots(gc::GcVisitObjectRoot, void*);
static auto& stopped = service_changed;

void register_threading_gc_roots()
{
    gc::GcRoots::register_visit_object_roots(interp::visit_flow_roots);
    gc::GcRoots::register_visit_object_roots(visit_monitor_roots);
}

RtThread* Thread::get_current_thread()
{
    assert(context.thread != nullptr);
    return context.thread;
}

RtThread* Thread::get_main_thread()
{
    assert(context.thread != nullptr);
    return main_thread;
}

bool Thread::is_vm_thread(RtThread* thread)
{
    return std::any_of(attached.begin(), attached.end(), [&](auto* c) { return c->thread == thread; });
}

void Thread::setup_internal_thread(RtThread* thread)
{
    assert(thread != nullptr);

    // Get internal thread class from corlib
    auto internal_thread_class = Class::get_corlib_types().cls_internal_thread;
    assert(internal_thread_class != nullptr);

    // Create internal thread object
    auto internal_thread_obj = static_cast<RtInternalThread*>(LEANCLR_NEWOBJ_INTERNAL(internal_thread_class, "Thread::setup_internal_thread").unwrap());

    internal_thread_obj->state = RtThreadState::Running;
    internal_thread_obj->handle = nullptr;
    internal_thread_obj->priority = static_cast<int32_t>(ThreadPriority::Normal);
    internal_thread_obj->thread_id = internal_thread_obj->managed_id = get_next_thread_id();
    thread->internal_thread = internal_thread_obj;
}

RtThread* Thread::attach_current_thread(RtAppDomain* app_domain)
{
    if (context.thread)
        return context.thread;
    if (!context.owns)
        execution.lock();
    interp::MachineState::initialize();

    // Get thread class from corlib
    auto thread_class = Class::get_corlib_types().cls_thread;
    assert(thread_class != nullptr);

    // Create thread object
    auto thread_obj = static_cast<RtThread*>(LEANCLR_NEWOBJ_INTERNAL(thread_class, "Thread::attach_current_thread").unwrap());

    context.thread = thread_obj;
    context.machine = &interp::MachineState::get_global_machine_state();
    unsigned counts[4] = {};
    for (auto* c : attached)
        ++counts[c->lane];
    context.lane = static_cast<unsigned>(std::min_element(counts, counts + 4) - counts);
    attached.push_back(&context);
    gc::GcRoots::register_slot(reinterpret_cast<RtObject**>(&context.thread));
    gc::GcRoots::register_slot(reinterpret_cast<RtObject**>(&context.exception));
    if (!main_thread)
        main_thread = thread_obj;
    setup_internal_thread(thread_obj);
    return thread_obj;
}

void Thread::detach(RtThread* thread)
{
    assert(thread != nullptr && thread == context.thread);
    abandon_mutexes();
    free_internal_thread(thread->internal_thread);
    gc::GcRoots::unregister_slot(reinterpret_cast<RtObject**>(&context.thread));
    gc::GcRoots::unregister_slot(reinterpret_cast<RtObject**>(&context.exception));
    for (auto* c : attached)
        if (c->waiting_for == &context)
            c->waiting_for = nullptr;
    attached.erase(std::find(attached.begin(), attached.end(), &context));
    interp::MachineState::release();
    delete context.statics;
    context = {};
    execution.unlock();
}

RtThread** Thread::get_all_attached_threads(size_t* size)
{
    assert(size != nullptr);
    assert(context.thread != nullptr);
    static thread_local std::vector<RtThread*> list;
    list.clear();
    for (auto* c : attached)
        list.push_back(c->thread);
    *size = list.size();
    return list.data();
}

RtResultVoid Thread::construct_internal_thread(RtThread* thread)
{
    auto internal_thread_class = Class::get_corlib_types().cls_internal_thread;

    // Create internal thread object
    auto internal_thread_obj = static_cast<RtInternalThread*>(LEANCLR_NEWOBJ_INTERNAL(internal_thread_class, "Thread::construct_internal_thread").unwrap());

    internal_thread_obj->handle = nullptr;
    internal_thread_obj->priority = static_cast<int32_t>(ThreadPriority::Normal);
    internal_thread_obj->thread_id = internal_thread_obj->managed_id = get_next_thread_id();
    internal_thread_obj->state = RtThreadState::Unstarted;
    thread->internal_thread = internal_thread_obj;

    RET_VOID_OK();
}

RtResultVoid Thread::free_internal_thread(vm::RtInternalThread* this_thread)
{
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
    auto* self = context.thread->internal_thread;
    set_state(self, RtThreadState::WaitSleepJoin);
    auto restore = utils::make_scope_exit([&] { clear_state(self, RtThreadState::WaitSleepJoin); });
    NativeScope native;
    if (milliseconds < 0)
    {
        for (;;)
            std::this_thread::sleep_for(std::chrono::hours(24));
    }
    if (milliseconds == 0)
        std::this_thread::yield();
    else
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

bool Thread::yield_internal()
{
    NativeScope native;
    std::this_thread::yield();
    return true;
}

void Thread::set_state(RtInternalThread* thread, RtThreadState state)
{
    assert(thread != nullptr);
    thread->state = static_cast<RtThreadState>(static_cast<int>(thread->state) | static_cast<int>(state));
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
    return thread->internal_thread->priority;
}

void Thread::set_priority_native(RtThread* thread, int32_t priority)
{
    thread->internal_thread->priority = priority;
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

bool Thread::join(RtThread* thread, int ms)
{
    auto* self = context.thread->internal_thread;
    set_state(self, RtThreadState::WaitSleepJoin);
    auto restore = utils::make_scope_exit([&] { clear_state(self, RtThreadState::WaitSleepJoin); });
    auto done = [&] { return (int(thread->internal_thread->state) & int(RtThreadState::Stopped)) != 0; };
    if (ms < 0)
    {
        stopped.wait(execution, done);
        return true;
    }
    return stopped.wait_for(execution, std::chrono::milliseconds(ms), done);
}

template <void (*run)(void*)>
static bool spawn_worker(void* launch)
{
    // Report OS thread creation failure even in C++ exception-free builds.
#if defined(_WIN32)
    if (_beginthread(run, 0, launch) != static_cast<uintptr_t>(-1))
        return true;
#elif defined(__unix__) || defined(__APPLE__) || defined(__EMSCRIPTEN_PTHREADS__)
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0)
    {
        pthread_t handle;

        bool started = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED) == 0 && pthread_create(
                                                                                               &handle, &attr,
                                                                                               [](void* data) -> void*
                                                                                               {
                                                                                                   run(data);
                                                                                                   return nullptr;
                                                                                               },
                                                                                               launch) == 0;
        pthread_attr_destroy(&attr);
        if (started)
            return true;
    }
#else
    (void)run;
#endif
    return false;
}

// Dispatch and accounting run with exclusive VM execution. The managed queue
// owns the work items, execution contexts and work-stealing queues.
static unsigned pool_size, running, pending;
static const metadata::RtMethodInfo* dispatch;
static std::condition_variable_any pool_changed;

int pool_busy()
{
    return static_cast<int>(running);
}

[[noreturn]] static void unhandled_worker_exception()
{
    if (auto* ex = Exception::get_current_exception())
    {
        host::Services::log(host::LogLevel::Error, "Unhandled worker exception");
        for (auto* e = ex; e; e = e->inner_exception)
        {
            utils::Utf8StringBuilder description;
            Exception::format_exception(e, description);
            host::Services::log(host::LogLevel::Error, description.get_const_chars());
            for (int i = 0; e->trace_ips && i < Array::get_array_length(e->trace_ips); ++i)
            {
                auto* f = Array::get_array_data_at<RtStackFrame*>(e->trace_ips, i);
                if (f && f->method && f->method->method)
                    host::Services::logf(host::LogLevel::Error, "%s at %s.%s", e->klass->name, f->method->method->parent->name, f->method->method->name);
            }
        }
        (void)Exception::report_unhandled_exception(ex);
    }
    std::terminate();
}

static void pool_worker(void*)
{
    auto* thread = Thread::attach_current_thread(nullptr);
    thread->internal_thread->threadpool_thread = true;
    Thread::set_state(thread->internal_thread, RtThreadState::Background);
    while (true)
    {
        if (!pool_changed.wait_for(execution, std::chrono::seconds(30), [] { return services_stopping || (pending && running < unsigned(pool_limit)); }) ||
            services_stopping)
            break;
        --pending;
        ++running;
        interp::RtStackObject result{};
        if (Runtime::invoke_stackobject_arguments_with_run_cctor(dispatch, nullptr, &result).is_err())
            unhandled_worker_exception();
        --running;
        stopped.notify_all();
    }
    --pool_size;
    stopped.notify_all();
    Thread::detach(thread);
}

void resize_pool(int limit)
{
    pool_limit = limit;
    while (pool_size < unsigned(limit) && pool_size < running + pending)
    {
        if (!spawn_worker<pool_worker>(nullptr))
            break;
        ++pool_size;
    }
    if (pending)
        pool_changed.notify_all();
}

bool request_pool_worker()
{
    if (services_stopping)
        return false;
    if (!dispatch)
    {
        auto k = metadata::RtModuleDef::get_corlib_module()->get_class_by_name("System.Threading.ThreadPoolWorkQueue", false, true);
        if (k.is_err() || Class::initialize_methods(k.unwrap()).is_err())
            return false;
        dispatch = Class::get_method_for_name(k.unwrap(), "Dispatch", 0, false);
        if (!dispatch)
            return false;
    }
    if (pool_size < unsigned(pool_limit) && running + pending >= pool_size)
    {
        if (spawn_worker<pool_worker>(nullptr))
            ++pool_size;
        else if (!pool_size)
            return false;
    }
    ++pending;
    pool_changed.notify_one();
    return true;
}

bool start_io_selector_worker()
{
    return spawn_worker<icalls::run_io_worker>(nullptr);
}

bool stop_services()
{
    if (workers != unsigned(timer_scheduler != nullptr) ||
        (!icalls::io_selector_idle() || attached.size() > 1 + pool_size + workers + icalls::io_selector_workers()))
        return false;
    if (!stopped.wait_for(execution, std::chrono::seconds(1), [] { return !pending && !running && (!timer_scheduler || timer_wait); }))
        return false;
    if (workers != unsigned(timer_scheduler != nullptr) ||
        (!icalls::io_selector_idle() || attached.size() > 1 + pool_size + workers + icalls::io_selector_workers()))
        return false;
    services_stopping = true;
    icalls::stop_io_selector();

    if (timer_scheduler)
        wake_event_waiters();
    pool_changed.notify_all();
    stopped.wait(execution, [] { return !pool_size && !timer_scheduler; });
    return attached.size() == 1 && !workers;
}

// Match the exact managed scheduler delegate in the pinned corlib. Never
// terminate an application thread based on its name or background flag.
static bool is_timer_scheduler(RtMulticastDelegate* start)
{
    auto* target = start->dele.target;
    if (target && target->klass->image->is_corlib() && !strcmp(target->klass->name, "ThreadHelper"))
    {
        auto* field = Class::get_field_for_name(target->klass, "_start", false);
        if (!field || Field::get_instance_value(field, target, &start).is_err() || !start)
            return false;
    }
    auto* method = start->dele.method;
    if (!method || !method->parent->image->is_corlib() || strcmp(method->name, "SchedulerThread"))
        return false;
    auto* outer = method->parent->declaring_class;
    return outer && !strcmp(outer->namespaze, "System.Threading") && !strcmp(outer->name, "Timer");
}

bool Thread::start_thread(RtThread* thread, vm::RtMulticastDelegate* start)
{
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    return false;
#else
    auto* internal = thread->internal_thread;
    if (!start || !(int(internal->state) & int(RtThreadState::Unstarted)))
        return false;

    struct Launch
    {
        RtObject* thread;
        RtObject* callback;
        RtObject* argument;
    };

    auto* launch = new (std::nothrow) Launch{reinterpret_cast<RtObject*>(thread), reinterpret_cast<RtObject*>(start), thread->thread_start_arg};
    if (!launch)
        return false;
    gc::GcRoots::register_slot(&launch->thread);
    gc::GcRoots::register_slot(&launch->callback);
    gc::GcRoots::register_slot(&launch->argument);
    ++workers;
    clear_state(internal, RtThreadState::Unstarted);
    static constexpr auto run = [](void* data)
    {
        auto* launch = static_cast<Launch*>(data);
        auto* thread = reinterpret_cast<RtThread*>(launch->thread);
        execution.lock();
        interp::MachineState::initialize();
        context.thread = thread;
        context.machine = &interp::MachineState::get_global_machine_state();
        unsigned counts[4] = {};
        for (auto* c : attached)
            ++counts[c->lane];
        context.lane = static_cast<unsigned>(std::min_element(counts, counts + 4) - counts);
        attached.push_back(&context);
        gc::GcRoots::register_slot(reinterpret_cast<RtObject**>(&context.thread));
        gc::GcRoots::register_slot(reinterpret_cast<RtObject**>(&context.exception));
        auto* callback = launch->callback;
        auto* invoke = Class::get_method_for_name(callback->klass, "Invoke", 0, false);
        int count = invoke ? 0 : 1;
        if (!invoke)
            invoke = Class::get_method_for_name(callback->klass, "Invoke", 1, false);
        if (!invoke || Runtime::invoke_object_arguments_with_run_cctor(invoke, callback, &launch->argument, count).is_err())
        {
            if (thread != timer_scheduler || !services_stopping)
                unhandled_worker_exception();
        }
        if (thread == timer_scheduler)
            timer_scheduler = nullptr;
        gc::GcRoots::unregister_slot(&launch->callback);
        gc::GcRoots::unregister_slot(&launch->argument);
        gc::GcRoots::unregister_slot(&launch->thread);
        delete launch;
        --workers;
        stopped.notify_all();
        detach(thread);
    };
    if (spawn_worker<+run>(launch))
    {
        if (is_timer_scheduler(start))
            timer_scheduler = thread;
        return true;
    }
    set_state(internal, RtThreadState::Unstarted);
    --workers;
    gc::GcRoots::unregister_slot(&launch->callback);
    gc::GcRoots::unregister_slot(&launch->argument);
    gc::GcRoots::unregister_slot(&launch->thread);
    delete launch;
    return false;
#endif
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
