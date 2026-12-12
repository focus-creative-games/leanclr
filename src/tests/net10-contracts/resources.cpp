#include "host/services.h"
#include "../aot-returns/test_assert.h"
#include "vm/gchandle.h"
#include "vm/class.h"
#include "vm/runtime.h"
#include "vm/settings.h"
#include "vm/rt_array.h"
#include "vm/array_class.h"
#include "vm/reflection.h"
#include "alloc/general_allocation.h"
#include <fstream>
#include <string>
#include "gc/garbage_collector.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#if defined(LEANCLR_EXECUTION_FULL)
#include "interp/machine_state.h"
#include "codegen/leanclr_common.h"
#include "metadata/aot_module.h"
#include "public/leanclr.h"
#include "vm/rt_thread.h"
#include "bcl/coreclr-net10/managed_layouts.h"
#include <future>
#include <thread>
#endif
#if defined(__EMSCRIPTEN__)
#include <emscripten/heap.h>
#elif defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#elif defined(__linux__)
#include <sys/resource.h>
#endif

using namespace leanclr;

static void check(bool condition)
{
    if (!condition)
        std::abort();
}

static size_t peak_resident_bytes()
{
    size_t peak_rss = 0;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS memory{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &memory, sizeof(memory)))
        peak_rss = memory.PeakWorkingSetSize;
#elif defined(__linux__)
    struct rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) == 0)
        peak_rss = static_cast<size_t>(usage.ru_maxrss) * 1024;
#endif
    return peak_rss;
}

static std::string runtime_directory;

static bool load(const char* name, const char* extension, host::FileData& data)
{
    std::ifstream file(runtime_directory + "/" + name + "." + extension, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const auto size = file.tellg();
    if (size < 0)
        return false;
    auto* bytes = static_cast<uint8_t*>(alloc::GeneralAllocation::malloc(static_cast<size_t>(size)));
    if (!bytes)
        return false;
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes), size))
    {
        alloc::GeneralAllocation::free(bytes);
        return false;
    }
    data = {bytes, static_cast<size_t>(size), false};
    return true;
}

#if defined(LEANCLR_EXECUTION_FULL)
static void test_host_threads()
{
    check(leanclr_attach_thread());
    const auto* getter = vm::Class::get_method_for_name(vm::Class::get_corlib_types().cls_thread, "get_CurrentThread", 0, false);
    check(getter != nullptr);
    auto current = [&]()
    {
        auto result = vm::Runtime::invoke_object_arguments_with_run_cctor(getter, nullptr, nullptr, 0);
        check(result.is_ok());
        auto* thread = static_cast<vm::RtThread*>(result.unwrap());
        check(thread == vm::Thread::get_current_thread());
        return thread;
    };
    check(current()->managed_thread_id == 1);
    check(leanclr_detach_thread());

    std::promise<vm::RtThread*> parked;
    std::promise<void> resume;
    auto published = parked.get_future();
    auto released = resume.get_future();
    std::thread native(
        [&]
        {
            check(!leanclr_leave_execution() && !leanclr_enter_execution() && !leanclr_detach_thread());
            check(leanclr_attach_thread() && leanclr_attach_thread());
            auto* first = current();
            int id = first->managed_thread_id;
            check(id != 1);
            {
                codegen::AotRootScope active(nullptr, 0, nullptr, 0);
                check(!leanclr_detach_thread() && !leanclr_leave_execution());
            }
            check(leanclr_leave_execution());
            check(!leanclr_detach_thread() && !leanclr_leave_execution());
            parked.set_value(first);
            released.wait();
            check(leanclr_enter_execution() && !leanclr_enter_execution());
            check(current() == first);
            check(leanclr_detach_thread());
            check(leanclr_attach_thread() && current()->managed_thread_id != id);
            check(leanclr_detach_thread());
        });
    auto* foreign = published.get();
    check(leanclr_attach_thread());
    gc::GarbageCollector::collect();
    check(gc::GarbageCollector::find_object_containing(foreign) == foreign);
    check(leanclr_detach_thread());
    resume.set_value();
    native.join();

    std::promise<void> attached;
    auto ready = attached.get_future();
    std::thread draining_host(
        [&]
        {
            check(leanclr_attach_thread());
            check(leanclr_leave_execution());
            attached.set_value();
            // An independent native thread can attach until shutdown closes admission.
            std::thread probe(
                []
                {
                    while (leanclr_attach_thread())
                    {
                        check(leanclr_detach_thread());
                        std::this_thread::yield();
                    }
                });
            probe.join();
            check(leanclr_enter_execution() && leanclr_detach_thread());
        });
    ready.wait();
    leanclr_shutdown_runtime();
    draining_host.join();
    check(vm::Runtime::get_state() == vm::Runtime::State::Stopped && !leanclr_attach_thread());
}

static void test_worker_stack_root()
{
    metadata::RtAotModuleData minimal_module{};
    minimal_module.module_name = "MinimalFixture";
    minimal_module.return_protocol = 3u << 8;
    const metadata::RtAotModuleData* modules[] = {&minimal_module};
    const metadata::RtAotModulesData registration{modules, 1, nullptr, 0};
    auto incompatible = metadata::AotModule::register_aot_modules(&registration);
    check(incompatible.is_err() && incompatible.unwrap_err() == RtErr::BadImageFormat);

    auto result = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(vm::Class::get_corlib_types().cls_byte, 8, "worker stack root");
    check(result.is_ok());
    auto* object = reinterpret_cast<vm::RtObject*>(result.unwrap());
    auto aot_result = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(vm::Class::get_corlib_types().cls_byte, 8, "worker AOT root");
    check(aot_result.is_ok());
    auto* aot_object = reinterpret_cast<vm::RtObject*>(aot_result.unwrap());
    vm::RtException* worker_exception = nullptr;
    vm::RtException* unwinding_exception = nullptr;
    auto* main_machine = &interp::MachineState::get_global_machine_state();
    std::promise<void> published, resume;
    auto ready = published.get_future();
    auto release = resume.get_future();
    std::thread worker(
        [&]
        {
            interp::MachineState::initialize();
            auto& machine = interp::MachineState::get_global_machine_state();
            check(&machine != main_machine);
            interp::RtStackObject slot{};
            slot.ptr = object;
            auto top = machine.enter_frame_from_icall_or_intrinsic(nullptr, &slot, 1, interp::InterpFrameRootScanMode::ExplicitObjectRoots);
            uintptr_t buffer[1]{};
            codegen::AotRootScope scope(buffer, 1, nullptr, 0);
            scope.assign({codegen::AotRootRange::from(aot_object)});
            auto allocate_exception = []
            {
                auto result = LEANCLR_NEWOBJ_INTERNAL(vm::Class::get_corlib_types().cls_exception, "worker exception root");
                check(result.is_ok());
                return reinterpret_cast<vm::RtException*>(result.unwrap());
            };
            worker_exception = allocate_exception();
            vm::Exception::set_current_exception(worker_exception);
            unwinding_exception = allocate_exception();
            interp::ExceptionFlow flow{};
            flow.throw_flow = true;
            flow.throw_data.ex = unwinding_exception;
            machine.exception_flows.push_back(flow);
            published.set_value();
            release.wait();
            check(vm::Exception::get_and_clear_current_exception() == worker_exception);
            machine.exception_flows.pop_back();
            machine.leave_frame_from_icall_or_intrinsic(top);
        });
    ready.wait();
    check(vm::Exception::get_current_exception() == nullptr);
    check(main_machine->exception_flows.empty());
    auto main_result = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(vm::Class::get_corlib_types().cls_byte, 8, "main AOT root");
    check(main_result.is_ok());
    auto* main_object = reinterpret_cast<vm::RtObject*>(main_result.unwrap());
    {
        auto stable_range = codegen::AotRootRange::from(main_object);
        codegen::AotRootScope main_scope(nullptr, 0, &stable_range, 1);
        gc::GarbageCollector::collect();
        check(gc::GarbageCollector::find_object_containing(object) == object);
        check(gc::GarbageCollector::find_object_containing(aot_object) == aot_object);
        check(gc::GarbageCollector::find_object_containing(worker_exception) == reinterpret_cast<vm::RtObject*>(worker_exception));
        check(gc::GarbageCollector::find_object_containing(unwinding_exception) == reinterpret_cast<vm::RtObject*>(unwinding_exception));
        resume.set_value();
        worker.join();
        gc::GarbageCollector::collect();
        check(gc::GarbageCollector::find_object_containing(worker_exception) == nullptr);
        check(gc::GarbageCollector::find_object_containing(unwinding_exception) == nullptr);
        check(gc::GarbageCollector::find_object_containing(object) == nullptr);
        check(gc::GarbageCollector::find_object_containing(aot_object) == nullptr);
        check(gc::GarbageCollector::find_object_containing(main_object) == main_object);
    }
    gc::GarbageCollector::collect();
    check(gc::GarbageCollector::find_object_containing(main_object) == nullptr);
}
#endif

#if defined(LEANCLR_EXECUTION_FULL) && LEANCLR_GC_MARK_SWEEP
static void benchmark_collection(bool incremental, size_t count, size_t rounds)
{
    using Clock = std::chrono::steady_clock;
    check(leanclr_attach_thread());
    const auto& types = vm::Class::get_corlib_types();
    auto array = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(types.cls_object, static_cast<int32_t>(count), "benchmark roots");
    check(array.is_ok());
    auto* roots = array.unwrap();
    auto handle = vm::GCHandle::new_handle(roots, false);
    auto replace = [&](size_t index)
    {
        auto child = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(types.cls_byte, static_cast<int32_t>(64 + (index & 127)), "benchmark allocation");
        check(child.is_ok());
        vm::Array::set_array_data_at<vm::RtObject*>(roots, static_cast<int32_t>(index & (count - 1)), child.unwrap());
    };
    for (size_t i = 0; i < count; ++i)
        replace(i);
    gc::GarbageCollector::collect();
    std::vector<double> pauses;
    auto pause = [&](auto operation)
    {
        const auto start = Clock::now();
        operation();
        pauses.push_back(std::chrono::duration<double, std::micro>(Clock::now() - start).count());
    };
    int64_t peak_heap = gc::GarbageCollector::get_used_size();
    const auto start = Clock::now();
    for (size_t round = 0; round < rounds; ++round)
    {
        int state = 0;
        if (incremental)
            pause(
                [&]
                {
                    check(leanclr_gc_begin(0));
                    state = 1;
                });
        else
            pause([] { gc::GarbageCollector::collect(); });
        for (size_t i = 0; i < count / 4; ++i)
        {
            replace(round * (count / 4) + i);
            if (state && (i % 64 == 63))
                pause([&] { state = leanclr_gc_step(250000, 512); });
            check(state >= 0 && state <= 3);
            if (state == 3)
                state = 0;
        }
        peak_heap = std::max(peak_heap, gc::GarbageCollector::get_used_size());
        while (state == 1 || state == 2)
            pause([&] { state = leanclr_gc_step(250000, 512); });
        check(state == 0 || state == 3);
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    for (size_t i = 0; i < count; ++i)
    {
        auto* child = vm::Array::get_array_data_at<vm::RtArray*>(roots, static_cast<int32_t>(i));
        check(child && child->length == 64 + static_cast<int32_t>(i & 127));
    }
    std::sort(pauses.begin(), pauses.end());
    auto percentile = [&](size_t pc) { return pauses[(pc * pauses.size() + 99) / 100 - 1]; };
    uint64_t fallbacks = 0, scratch = 0;
    check(leanclr_gc_stats(&fallbacks, &scratch));
    std::printf("{\"mode\":\"%s\",\"rounds\":%zu,\"roots\":%zu,\"pauses\":%zu,\"p95_us\":%.3f,\"p99_us\":%.3f,"
                "\"max_us\":%.3f,\"allocations_per_second\":%.0f,\"sampled_heap_bytes\":%lld,\"peak_rss_bytes\":%zu,"
                "\"last_scratch_peak_bytes\":%llu,\"fallbacks\":%llu}\n",
                incremental ? "incremental" : "full", rounds, count, pauses.size(), percentile(95), percentile(99), pauses.back(),
                double(count / 4) * rounds / seconds, static_cast<long long>(peak_heap), peak_resident_bytes(), static_cast<unsigned long long>(scratch),
                static_cast<unsigned long long>(fallbacks));
    vm::GCHandle::free_handle(handle);
    check(leanclr_detach_thread());
    vm::Runtime::shutdown();
}

static void test_incremental_handles()
{
    auto make = []
    {
        auto result = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(vm::Class::get_corlib_types().cls_byte, 64, "incremental handle test");
        check(result.is_ok());
        return static_cast<vm::RtObject*>(result.unwrap());
    };
    auto collect = []
    {
        check(leanclr_gc_begin(0));
        check(!leanclr_gc_begin(0));
        int phase;
        unsigned steps = 0;
        do
        {
            phase = leanclr_gc_step(0, 32);
            check(phase >= 0 && phase <= 2 && ++steps < 100000);
        } while (phase != 0);
        check(steps > 1);
    };

    auto* key = make();
    void* root = vm::GCHandle::new_handle(key, false);
    auto* middle = make();
    auto* value = make();
    void* tail = vm::GCHandle::new_dependent_handle(middle, value);
    void* head = vm::GCHandle::new_dependent_handle(key, middle);
    void* weak = vm::GCHandle::new_weakref_handle(value, false);
    collect();
    check(vm::GCHandle::get_target(weak) == value);
    vm::GCHandle::free_handle(root);
    collect();
    check(!vm::GCHandle::get_target(weak) && !vm::GCHandle::get_dependent_handle_target(head));
    vm::GCHandle::free_handle(weak);
    check(vm::GCHandle::free_dependent_handle(tail) && vm::GCHandle::free_dependent_handle(head));
    uint64_t fallbacks, peak;
    check(leanclr_gc_stats(&fallbacks, &peak) && !fallbacks && peak > 0);
    check(leanclr_gc_begin(1));
    check(leanclr_gc_step(0, 1) == 3);
    check(leanclr_gc_stats(&fallbacks, nullptr) && fallbacks == 1);
    check(leanclr_gc_begin(0));
    while (gc::GcPressure::get_bytes_allocated_since_last_gc() < gc::GC_DEFAULT_BYTE_THRESHOLD)
        make();
    check(leanclr_gc_step(0, 1) == 1);
    while (gc::GcPressure::get_bytes_allocated_since_last_gc() < 2 * gc::GC_DEFAULT_BYTE_THRESHOLD)
        make();
    check(leanclr_gc_step(0, 1) == 3);
    check(leanclr_gc_begin(0));
    gc::GcPressure::record_external(gc::GC_DEFAULT_BYTE_THRESHOLD);
    check(leanclr_gc_step(0, 1) == 3);
}
#endif

int main(int argc, char** argv)
{
    configure_test_assertions();
    const size_t count = argc > 1 ? static_cast<size_t>(std::strtoul(argv[1], nullptr, 10)) : 16384;
    const size_t iterations = argc > 2 ? static_cast<size_t>(std::strtoul(argv[2], nullptr, 10)) : 100000;
    check(count != 0 && count <= 1048576 && (count & (count - 1)) == 0 && iterations != 0);
    vm::RtObject fallback{};
    std::vector<vm::RtObject*> objects;
    const bool membership = argc > 3 && argv[3][0] != 0;
    double vm_startup_ms = 0;
    if (membership)
    {
        runtime_directory = argv[3];
        if (!host::Services::set_file_loader(load))
            leanclr::panic("Configure file loader before host services are used");
        const auto startup_begin = std::chrono::steady_clock::now();
        check(vm::Runtime::initialize().is_ok());
        vm_startup_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startup_begin).count();
#if defined(LEANCLR_EXECUTION_FULL)
        if (argc == 5 && std::string(argv[4]) == "host-threads")
        {
            test_host_threads();
            return 0;
        }
#if LEANCLR_GC_MARK_SWEEP
        if (argc == 5 && (std::string(argv[4]) == "bench-full" || std::string(argv[4]) == "bench-incremental"))
        {
            check(count >= 128);
            benchmark_collection(std::string(argv[4]) == "bench-incremental", count, iterations);
            return 0;
        }
        if (argc == 5 && std::string(argv[4]) == "incremental")
        {
            check(!leanclr_gc_begin(0) && leanclr_gc_step(0, 1) == -1);
            check(leanclr_attach_thread());
            test_incremental_handles();
            check(leanclr_detach_thread());
            vm::Runtime::shutdown();
            return 0;
        }
#endif
        if (argc == 5 && std::string(argv[4]) == "worker-root")
        {
            test_worker_stack_root();
            return 0;
        }
#endif
        auto reference_array = vm::ArrayClass::get_szarray_class_from_element_class(vm::Class::get_corlib_types().cls_string);
        check(reference_array.is_ok());
        auto early_handle = vm::Reflection::get_net10_method_table(reference_array.unwrap()->by_val);
        check(early_handle.is_ok() && vm::Class::initialize_all(reference_array.unwrap()).is_ok());
        auto ready_handle = vm::Reflection::get_net10_method_table(reference_array.unwrap()->by_val);
        check(ready_handle.is_ok() && ready_handle.unwrap() == early_handle.unwrap());
        check((*static_cast<const uint32_t*>(ready_handle.unwrap()) & 0x01000000u) != 0);
        const auto* integer = vm::Class::get_corlib_types().cls_int32;
        auto existing = vm::Reflection::get_net10_method_table(integer->by_val);
        check(existing.is_ok());
        auto candidate = vm::ArrayClass::get_array_class_from_element_klass(integer, 7);
        check(candidate.is_ok());
        const size_t old_limit = vm::Settings::get_max_runtime_type_handles();
        const size_t old_count = vm::Reflection::get_net10_type_handle_count();
        vm::Settings::set_max_runtime_type_handles(old_count);
        for (int i = 0; i < 32; ++i)
        {
            auto rejected = vm::Reflection::get_net10_method_table(candidate.unwrap()->by_val);
            check(rejected.is_err() && rejected.unwrap_err() == RtErr::OutOfMemory);
            check(vm::Reflection::get_net10_type_handle_count() == old_count);
            auto retained = vm::Reflection::get_net10_method_table(integer->by_val);
            check(retained.is_ok() && retained.unwrap() == existing.unwrap());
        }
        vm::Settings::set_max_runtime_type_handles(old_limit);
        check(vm::Reflection::get_net10_method_table(candidate.unwrap()->by_val).is_ok());
        auto* byte_type = vm::Class::get_corlib_types().cls_byte;
        for (int i = 0; i < 64; ++i)
            for (int j = 0; j < 128; ++j)
            {
                auto array = LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(byte_type, (i + 1) * 8, "resource benchmark");
                check(array.is_ok());
                objects.push_back(reinterpret_cast<vm::RtObject*>(array.unwrap()));
            }
    }
    else
        objects.push_back(&fallback);
    std::vector<void*> handles;
    std::vector<vm::RtObject**> slots;
    for (size_t i = 0; i < count; ++i)
    {
        auto* handle = vm::GCHandle::new_handle(objects[i % objects.size()], false);
        check(handle != nullptr);
        handles.push_back(handle);
        slots.push_back(vm::GCHandle::get_target_slot(handle));
    }
    uintptr_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (size_t i = 0; i < iterations; ++i)
    {
        const size_t index = (i * 131) & (count - 1);
        auto* handle = vm::GCHandle::get_handle_by_target_slot(slots[index]);
        check(handle == handles[index]);
        checksum ^= reinterpret_cast<uintptr_t>(handle);
    }
    const auto middle = std::chrono::steady_clock::now();
    for (size_t i = 0; membership && i < iterations; ++i)
    {
        auto* object = objects[(i * 131) % objects.size()];
        const auto* interior = reinterpret_cast<const uint8_t*>(object) + sizeof(vm::RtObject);
        check(gc::GarbageCollector::find_object_containing(interior) == object);
        checksum ^= reinterpret_cast<uintptr_t>(object);
        check(gc::GarbageCollector::find_object_containing(reinterpret_cast<const void*>(~uintptr_t{0})) == nullptr);
    }
    const auto end = std::chrono::steady_clock::now();
    const double slot_ns = std::chrono::duration<double, std::nano>(middle - start).count() / iterations;
    const double membership_ns = std::chrono::duration<double, std::nano>(end - middle).count() / iterations;
    size_t wasm_heap = 0;
#if defined(__EMSCRIPTEN__)
    wasm_heap = emscripten_get_heap_size();
#endif
    const size_t peak_rss = peak_resident_bytes();
    const auto managed_heap_bytes = gc::GarbageCollector::get_used_size();
    auto* old_slot = slots.front();
    for (auto* handle : handles)
        vm::GCHandle::free_handle(handle);
    check(vm::GCHandle::get_handle_by_target_slot(old_slot) == nullptr);
    check(vm::GCHandle::get_handle_by_target_slot(reinterpret_cast<vm::RtObject**>(uintptr_t{1})) == nullptr);
    double full_gc_ms = 0;
    if (membership)
    {
        const auto gc_begin = std::chrono::steady_clock::now();
        gc::GarbageCollector::collect();
        full_gc_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - gc_begin).count();
        check(gc::GarbageCollector::find_object_containing(objects.front()) == nullptr);
        gc::GarbageCollector::collect();
        check(gc::GarbageCollector::find_object_containing(objects.back()) == nullptr);
    }
    std::printf("{\"handles\":%zu,\"objects\":%zu,\"iterations\":%zu,\"slot_ns\":%.3f,\"membership_pair_ns\":%.3f,"
                "\"vm_startup_ms\":%.6f,\"full_gc_ms\":%.6f,\"managed_heap_bytes\":%lld,\"wasm_heap_bytes\":%zu,"
                "\"peak_rss_bytes\":%zu,\"checksum\":%llu}\n",
                count, objects.size(), iterations, slot_ns, membership_ns, vm_startup_ms, full_gc_ms, static_cast<long long>(managed_heap_bytes), wasm_heap,
                peak_rss, static_cast<unsigned long long>(checksum));
}
