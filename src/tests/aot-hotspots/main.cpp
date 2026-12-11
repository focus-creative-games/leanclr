#include "codegen/leanclr_common.h"
#include "bcl/mono/managed_layouts.h"
#include "vm/rt_exception.h"
#include "interp/eval_stack_op.h"
#include "vm/rt_array.h"
#include "vm/gc.h"
#include "vm/rt_string.h"
#include "utils/string_builder.h"
#include "host/services.h"
#include "alloc/general_allocation.h"
#include "metadata/module_def.h"
#include "vm/assembly.h"
#include "vm/class.h"
#include "vm/method.h"
#include "vm/generic_method.h"
#include "metadata/metadata_cache.h"
#include "vm/runtime.h"
#include "vm/settings.h"
#include "profile/profile.h"
#include "gc/mark_sweep/small_heap_arena.h"
#include <chrono>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <unordered_set>

using namespace leanclr;
#ifdef HOTSPOT_AOT
extern metadata::RtAotModulesData g_aot_modules_data;
#endif
static std::string library_path;

static bool load(const char* name, const char* extension, host::FileData& data)
{
    std::ifstream file(library_path + "/" + name + "." + extension, std::ios::binary | std::ios::ate);
    if (!file)
        return false;
    const auto length = file.tellg();
    if (length < 0)
        return false;
    auto* bytes = static_cast<uint8_t*>(alloc::GeneralAllocation::malloc(static_cast<size_t>(length)));
    if (!bytes)
        return false;
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes), length))
    {
        alloc::GeneralAllocation::free(bytes);
        return false;
    }
    data = {bytes, static_cast<size_t>(length), false};
    return true;
}

static void require(bool ok, const char* message)
{
    if (!ok)
    {
        std::fprintf(stderr, "%s\n", message);
        // Failed tests may still own live runtime workers. Skip global
        // teardown on this path so it cannot mask the original assertion.
        std::fflush(nullptr);
        std::_Exit(1);
    }
}

static alloc::MemoryCallbacks original_allocators;
static bool deny_allocations;
static int mallocs_before_failure = -1;
static size_t live_aligned_allocations;

static void* failing_calloc(size_t count, size_t size)
{
    return deny_allocations ? nullptr : original_allocators.calloc(count, size);
}

static void* failing_malloc(size_t size)
{
    if (deny_allocations || mallocs_before_failure == 0)
        return nullptr;
    if (mallocs_before_failure > 0)
        --mallocs_before_failure;
    return original_allocators.malloc(size);
}

static void* counted_aligned_malloc(size_t size, size_t alignment)
{
    void* result = original_allocators.aligned_malloc(size, alignment);
    if (result)
        ++live_aligned_allocations;
    return result;
}

static void counted_aligned_free(void* ptr)
{
    if (ptr)
    {
        require(live_aligned_allocations > 0, "aligned allocation ownership");
        --live_aligned_allocations;
    }
    original_allocators.aligned_free(ptr);
}

static void cached_arrays()
{
    vm::SzArrayAllocationCache cache{};
    auto* ints = vm::Class::get_corlib_types().cls_int32;
    auto* longs = vm::Class::get_corlib_types().cls_int64;
    auto negative = LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ints, -1, cache, "native-cache-test");
    require(negative.is_err() && negative.unwrap_err() == RtErr::Overflow && !cache.klass, "negative length must not publish cache");
    auto empty = LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ints, 0, cache, "native-cache-test");
    require(empty.is_ok() && empty.unwrap()->length == 0, "empty cached array");
    auto* int_array_class = cache.klass;
    auto switched = LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(longs, 17, cache, "native-cache-test");
    require(switched.is_ok() && cache.klass != int_array_class && cache.element_size == 8, "cache element change");
    auto* bytes = reinterpret_cast<uint8_t*>(&switched.unwrap()->first_data);
    for (size_t i = 0; i < 17 * sizeof(int64_t); ++i)
        require(bytes[i] == 0, "cached arrays must be zero initialized");
    auto warm = LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ints, 1, cache, "native-cache-test");
    require(warm.is_ok(), "warm cache before injected OOM");
#if LEANCLR_GC_DEBUG
    auto* site = static_cast<const gc::GcAllocSite*>(warm.unwrap()->__sync_block);
    require(site && site->kind == gc::GcAllocSiteKind::Codegen, "array allocation must preserve GC debug site");
#endif
    const int64_t before = gc::GarbageCollector::get_used_size();
    const int64_t pressure_before = gc::GcPressure::get_bytes_allocated_since_last_gc();
    const int64_t lifetime_before = gc::GcPressure::get_total_allocated_bytes();
    deny_allocations = true;
    auto oom = LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ints, INT32_MAX, cache, "native-cache-test");
    deny_allocations = false;
    require(oom.is_err() && oom.unwrap_err() == RtErr::OutOfMemory, "cached array OOM must propagate");
    require(gc::GarbageCollector::get_used_size() == before, "failed allocation must not charge bytes");
    require(gc::GcPressure::get_bytes_allocated_since_last_gc() == pressure_before && gc::GcPressure::get_total_allocated_bytes() == lifetime_before,
            "failed allocation must not alter GC pressure/lifetime bytes");
    require(cache.klass == int_array_class, "failed allocation must preserve valid metadata cache");
    require(LEANCLR_CODEGEN_NEW_SZARRAY_CACHED(ints, 3, cache, "native-cache-test").is_ok(), "cache must recover after OOM");
    static_assert(sizeof(vm::SzArrayAllocationCache) <= 2 * sizeof(void*), "cache size budget");
}

static void arena_boundaries()
{
    // Cursor state reuses the old count slot; do not increase arena metadata.
    static_assert(sizeof(gc::SmallHeapArena) <= 4 * sizeof(void*) + 256 + sizeof(uint64_t), "arena metadata size budget");
    const size_t cases[][2] = {{16, 2048}, {24, 65}, {96, 170}, {256, 64}, {8192, 2}};
    auto* object_class = vm::Class::get_corlib_types().cls_object;
    for (const auto& entry : cases)
    {
        const size_t block_size = entry[0], count = entry[1];
        // Include unusable trailing bytes: the cursor may never reach them.
        void* memory = alloc::GeneralAllocation::aligned_malloc(block_size * count + 7, gc::GC_ALIGN);
        require(memory != nullptr, "allocate test arena");
        std::memset(memory, 0, block_size * count + 7);
        gc::SmallHeapArena arena(memory, block_size * count + 7, block_size);
        std::vector<vm::RtObject*> initial;
        std::unordered_set<void*> live;
        const size_t first = count / 2;
        gc::GCAliveObjectBitmap marks;
        for (size_t i = 0; i < first; ++i)
        {
            auto* obj = static_cast<vm::RtObject*>(arena.allocate_block());
            require(obj != nullptr, "fresh arena allocation");
            std::memset(obj, 0x5A, block_size);
            obj->klass = object_class;
            initial.push_back(obj);
            if ((i & 1) == 0)
            {
                marks.mark(obj);
                live.insert(obj);
            }
        }
        require(!arena.is_full(), "partially unused arena remains available");
        require(arena.find_object_containing(static_cast<uint8_t*>(memory) + first * block_size) == nullptr, "virgin blocks are not allocated objects");
        require(arena.sweep(marks) == first / 2, "partial sweep preserves marked blocks");
        size_t added = 0;
        while (auto* raw = arena.allocate_block())
        {
            require(live.insert(raw).second, "allocation may not overlap surviving object");
            auto* bytes = static_cast<uint8_t*>(raw);
            for (size_t i = 0; i < block_size; ++i)
                require(bytes[i] == 0, "fresh/recycled arena block must be entirely zeroed");
            static_cast<vm::RtObject*>(raw)->klass = object_class;
            ++added;
        }
#if LEANCLR_GC_DEBUG
        require(added == count - first, "quarantined blocks must not be reused");
#else
        require(added == count - (first + 1) / 2, "recycled blocks and virgin tail must both remain allocatable");
#endif
        require(arena.is_full() && arena.allocate_block() == nullptr, "full cursor is bounded");
        for (size_t i = 0; i < first; i += 2)
        {
            auto* bytes = reinterpret_cast<uint8_t*>(initial[i]);
            for (size_t j = sizeof(vm::RtObject); j < block_size; ++j)
                require(bytes[j] == 0x5A, "surviving payload must remain intact");
        }
        gc::GCAliveObjectBitmap empty;
        arena.sweep(empty);
#if LEANCLR_GC_DEBUG
        require(arena.is_full(), "debug quarantine must keep exhausted arena unavailable");
        // Directly owned arenas are outside the heap's lifetime; release their
        // diagnostic copies when this test destroys the backing storage.
        for (size_t i = 0; i < count; ++i)
        {
            auto* obj = reinterpret_cast<vm::RtObject*>(static_cast<uint8_t*>(memory) + i * block_size);
            alloc::GeneralAllocation::free(obj->__sync_block);
            obj->__sync_block = nullptr;
        }
#else
        require(arena.is_empty(), "fully swept arena becomes empty");
        for (size_t i = 0; i < count; ++i)
        {
            auto* raw = static_cast<uint8_t*>(arena.allocate_block());
            require(raw != nullptr, "refill after full sweep");
            for (size_t j = 0; j < block_size; ++j)
                require(raw[j] == 0, "swept blocks remain zero initialized");
        }
        require(arena.allocate_block() == nullptr, "recycled full arena is bounded");
#endif
    }
#if !LEANCLR_GC_DEBUG
    gc::SizeClassPool pool(16384, 96, gc::GC_ALIGN);
    deny_allocations = true;
    require(pool.allocate_block() == nullptr, "arena-vector OOM rolls back refill");
    deny_allocations = false;
    const size_t aligned_before = live_aligned_allocations;
    // Permit vector capacity growth, then fail the arena metadata allocation
    // after its aligned payload was obtained. The payload must roll back.
    mallocs_before_failure = 1;
    require(pool.allocate_block() == nullptr, "arena metadata OOM propagates");
    mallocs_before_failure = -1;
    require(live_aligned_allocations == aligned_before, "partial arena payload must be freed on OOM");
    auto* recovered = static_cast<vm::RtObject*>(pool.allocate_block());
    require(recovered != nullptr, "pool refill recovers after OOM");
    recovered->klass = object_class;
    gc::GCAliveObjectBitmap empty;
    int64_t freed = 0;
    pool.sweep(empty, freed);
    require(freed == 96, "recovered arena remains sweepable and correctly charged");
    require(live_aligned_allocations == aligned_before, "recovered arena payload must be freed after sweep");
#endif
    std::puts("Arena virgin/recycled/tail/bitmap/quarantine/OOM boundaries passed");
}

#include "public/leanclr.h"
#include "metadata/aot_module.h"
#include "vm/internal_calls.h"
#include <thread>
#include <chrono>
#include <algorithm>

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
static const metadata::RtMethodInfo* callback_method;
static thread_local int depth, callbacks_seen;

static void nested_callback(LeanclrMethodPointer, const LeanclrMethodInfo*, const LeanclrStackObject*, LeanclrStackObject*, LeanclrException** ex)
{
    require(leanclr_leave_execution(), "callback leaves");
    ++callbacks_seen;
    if (++depth == 1)
    {
        require(leanclr_enter_execution(), "callback enters");
        require(vm::Runtime::invoke_with_run_cctor(callback_method, nullptr, nullptr).is_ok(), "nested callback");
        require(leanclr_leave_execution(), "nested callback leaves");
    }
    else
    {
        std::thread collector(
            []
            {
                require(leanclr_attach_thread(), "nested collector attaches");
                gc::GarbageCollector::collect();
                require(leanclr_detach_thread(), "nested collector detaches");
            });
        collector.join();
    }
    --depth;
    require(leanclr_enter_execution(), "callback returns");
    *ex = nullptr;
}
#endif
int main(int argc, char** argv)
{
    std::setbuf(stdout, nullptr);
    interp::RtStackObject dirty{};
    dirty.i32 = -1;
    interp::EvalStackOp::set_return(&dirty, false);
    require(dirty.i32 == 0, "zero extend boolean");
    interp::EvalStackOp::set_return(&dirty, int8_t(-2));
    require(dirty.i32 == -2, "sign extend byte");
    interp::EvalStackOp::set_return(&dirty, uint16_t(65535));
    require(dirty.i32 == 65535, "zero extend char");
    require(argc == 2, "Usage: hotspot-tests managed-dir");

    library_path = argv[1];
    original_allocators = alloc::GeneralAllocation::get_memory_callbacks();
    auto callbacks = original_allocators;
    callbacks.calloc = failing_calloc;
    callbacks.malloc = failing_malloc;
    callbacks.aligned_malloc = counted_aligned_malloc;
    callbacks.aligned_free = counted_aligned_free;
    require(alloc::GeneralAllocation::set_memory_callbacks(callbacks), "install failure injection before startup");
    require(host::Services::set_file_loader(load), "Set loader");
#ifdef HOTSPOT_AOT
    auto old = *g_aot_modules_data.modules[0];
    old.return_protocol &= 7;
    const metadata::RtAotModuleData* mods[] = {&old};
    metadata::RtAotModulesData legacy{mods, 1, nullptr, 0};
    require(metadata::AotModule::register_aot_modules(&legacy).is_err(), "legacy AOT must be rejected");
    old.return_protocol |= 1u << 8;
    require(metadata::AotModule::register_aot_modules(&legacy).is_err(), "v1 untyped dispatch must be rejected");
    vm::Settings::set_aot_modules_data(&g_aot_modules_data);
#endif
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    auto native = +[]() noexcept
    {
        LeanclrException* ex = nullptr;
        nested_callback(nullptr, nullptr, nullptr, nullptr, &ex);
    };
    leanclr_register_internal_call_func("HotspotFixtures::NativeCallback()", native, nested_callback);
    vm::InternalCalls::register_lite_internal_call("HotspotFixtures::NativeCallback()", native);
#endif
    require(vm::Runtime::initialize().is_ok(), "Initialize runtime");
    auto assembly = vm::Assembly::load_by_name("HotspotFixtures");
    require(assembly.is_ok(), "Load fixture");
    auto type = assembly.unwrap()->mod->get_class_by_name("HotspotFixtures", false, false);
    require(type.is_ok() && type.unwrap(), "Find fixture class");
    require(vm::Class::initialize_all(type.unwrap()).is_ok(), "Initialize fixture class");
    for (const char* name : {"Casts", "Delegates", "Arrays", "Errors"})
    {
        auto* method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), name);
        require(method != nullptr, "Find boundary entry");
#ifdef HOTSPOT_AOT
        require(std::strcmp(name, "Errors") == 0 || method->invoker_type == metadata::RtInvokerType::Aot, "Boundary entry must be AOT");
#else
        require(method->invoker_type == metadata::RtInvokerType::Interpreter, "Boundary entry must be interpreted");
#endif
        auto result = vm::Runtime::invoke_with_run_cctor(method, nullptr, nullptr);
        if (result.is_err())
        {
            auto* error = vm::Exception::get_and_clear_current_exception();
            if (error && error->message)
            {
                auto chars = vm::String::get_chars_ptr(error->message);
                for (int32_t i = 0; i < vm::String::get_length(error->message); ++i)
                    std::fputc(chars[i] < 128 ? static_cast<char>(chars[i]) : '?', stderr);
                std::fputc('\n', stderr);
            }
            if (error)
                (void)vm::Exception::report_unhandled_exception(error);
            std::fprintf(stderr, "%s failed: %d %s\n", name, static_cast<int>(result.unwrap_err()),
                         error ? reinterpret_cast<vm::RtObject*>(error)->klass->name : "no managed exception");
        }
        require(result.is_ok() && result.unwrap() && *reinterpret_cast<int32_t*>(result.unwrap() + 1) == 0, name);
        std::printf("%s passed\n", name);
    }
    const auto* fallback = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "StaticInterpreted");
    require(fallback && fallback->invoker_type == metadata::RtInvokerType::Interpreter, "Delegate fallback target must be interpreted");
    cached_arrays();
    arena_boundaries();
    std::puts("Cached array negative/zero/mixed-element/OOM/recovery tests passed");
    // Exercise runtime/IL-level bindings directly. Mono BCL CreateDelegate's
    // reflection validator currently rejects enum/underlying return aliases,
    // whereas .NET accepts them. The typed fast path must nevertheless never
    // reinterpret a packed primitive ABI as a legacy enum ABI.
    const char* factories[] = {"GetEnumDelegate", "GetIntDelegate", "GetWideEnumDelegate", "GetWideIntDelegate"};
    const char* targets[] = {"IntReturn", "EnumReturn", "WideIntReturn", "WideEnumReturn"};
    const char* callers[] = {"CallEnum", "CallInt", "CallWideEnum", "CallWideInt"};
    for (int direction = 0; direction < 4; ++direction)
    {
        const auto* get = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), factories[direction]);
        require(get != nullptr, "Find alias delegate factory");
        auto value = vm::Runtime::invoke_with_run_cctor(get, nullptr, nullptr);
        require(value.is_ok(), "Create return-alias delegate");
        require(value.unwrap() != nullptr, "Non-null alias delegate");
        auto* delegate_value = reinterpret_cast<vm::RtMulticastDelegate*>(value.unwrap());
        delegate_value->dele.method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), targets[direction]);
        const auto* call = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), callers[direction]);
        const void* args[] = {delegate_value};
        require(call && delegate_value->dele.method, "Find alias target/caller");
        auto result = vm::Runtime::invoke_with_run_cctor(call, nullptr, args);
        require(result.is_ok() && result.unwrap(), "Invoke return-alias delegate");
        const uint64_t bits = direction < 2 ? static_cast<uint32_t>(*reinterpret_cast<int32_t*>(result.unwrap() + 1))
                                            : static_cast<uint64_t>(*reinterpret_cast<int64_t*>(result.unwrap() + 1));
        require(bits == (direction < 2 ? UINT64_C(0xFEDCBA98) : UINT64_C(0xFEDCBA9876543210)), "Return alias must use target's actual ABI");
    }
    std::puts("Enum/underlying return ABI alias tests passed");
    int64_t previous_used = 0;
    for (int repeat = 0; repeat < 8; ++repeat)
    {
        for (const char* name : {"PrepareGC", "VerifyGC", "ReleaseGC"})
        {
            const auto* method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), name);
            require(method != nullptr, "Find GC boundary entry");
            auto result = vm::Runtime::invoke_with_run_cctor(method, nullptr, nullptr);
            require(result.is_ok(), "Cached reference-containing arrays survive collection");
            // Collection is deliberately at the host boundary, never inserted
            // into an allocation helper with unverified safepoint assumptions.
            gc::GarbageCollector::collect();
        }
        const int64_t used = gc::GarbageCollector::get_used_size();
        if (repeat > 1)
            require(used == previous_used, "Repeated allocation/release must reach bounded retained object bytes");
        previous_used = used;
    }
    std::puts("GC survival and bounded retained-object accounting passed");
    auto invoke_finalizer_case = [&](const char* name)
    {
        const auto* method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), name);
        require(method != nullptr, "Find array/finalizer entry");
        std::printf("Testing %s\n", name);
        auto result = vm::Runtime::invoke_with_run_cctor(method, nullptr, nullptr);
        if (result.is_err())
        {
            auto* ex = vm::Exception::get_and_clear_current_exception();
            for (; ex; ex = ex->inner_exception)
            {
                std::fprintf(stderr, "Exception %s\n", ex->klass->name);
                if (ex->message)
                {
                    utils::Utf8StringBuilder message(vm::String::get_chars_ptr(ex->message), vm::String::get_length(ex->message));
                    std::fprintf(stderr, "Exception message %s\n", message.get_const_chars());
                }
                for (int i = 0; ex->trace_ips && i < vm::Array::get_array_length(ex->trace_ips); ++i)
                {
                    auto* f = vm::Array::get_array_data_at<vm::RtStackFrame*>(ex->trace_ips, i);
                    if (f && f->method && f->method->method)
                        std::fprintf(stderr, "Exception frame %s.%s\n", f->method->method->parent->name, f->method->method->name);
                }
            }
        }
        require(result.is_ok(), name);
    };
    invoke_finalizer_case("PrepareFinalizerArray");
    gc::GarbageCollector::collect();
    gc::GarbageCollector::collect();
    invoke_finalizer_case("VerifyFinalizerAlive");
    invoke_finalizer_case("ReleaseGC");
    gc::GarbageCollector::collect();
    gc::GarbageCollector::collect();
    gc::GarbageCollector::collect();
    invoke_finalizer_case("VerifyFinalizerReleased");
    std::puts("Reference-array element finalization passed");
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#ifdef HOTSPOT_AOT
    require(vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "ThreadProbe")->invoker_type == metadata::RtInvokerType::Aot,
            "ThreadProbe must be AOT");
#endif
    callback_method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "CallbackProbe");
    invoke_finalizer_case("CallbackProbe");
    require(callbacks_seen == 2 && !depth, "both nested callbacks executed");
    invoke_finalizer_case("PrepareWeak");
    gc::GarbageCollector::collect();
    invoke_finalizer_case("CheckWeak");
    invoke_finalizer_case("ThreadProbe");
    invoke_finalizer_case("Stress");
    invoke_finalizer_case("Graph");
    invoke_finalizer_case("Services");
    invoke_finalizer_case("AsyncDelegateProbe");
    invoke_finalizer_case("ExceptionFilterProbe");
    invoke_finalizer_case("NestedCatchLeaveProbe");
    invoke_finalizer_case("CultureProbe");
#ifndef __EMSCRIPTEN__
    invoke_finalizer_case("PlatformProbe");
    invoke_finalizer_case("GenericBclProbe");
    invoke_finalizer_case("FileProbe");
    invoke_finalizer_case("CompressionProbe");
    invoke_finalizer_case("NetworkProbe");
    invoke_finalizer_case("SocketProbe");
    invoke_finalizer_case("DatagramProbe");
    invoke_finalizer_case("CryptoProbe");
    invoke_finalizer_case("HttpProbe");
    invoke_finalizer_case("HttpClientProbe");
    if (std::getenv("LEANCLR_TEST_TLS_PORT"))
        invoke_finalizer_case("TlsProbe");
    invoke_finalizer_case("EmitDifference");
#endif
    auto* walker = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "WalkInterpreted");
    require(walker->invoker_type == metadata::RtInvokerType::Interpreter && walker->interp_data && walker->interp_data->heap_graph, "mixed graph walker");
    for (const char* name : {"Walk", "HeapKernel"})
    {
        const auto* method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), name);
#ifdef HOTSPOT_AOT
        require(method->invoker_type == metadata::RtInvokerType::Aot, name);
#else
        require(method->interp_data && method->interp_data->heap_arguments && method->interp_data->heap_graph == (std::strcmp(name, "Walk") == 0), name);
#endif
    }
    invoke_finalizer_case("Events");
    invoke_finalizer_case("LockErrors");
#ifdef HOTSPOT_AOT
    require(vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "SpinProbe")->invoker_type == metadata::RtInvokerType::Aot,
            "SpinProbe must be AOT");
#endif
    invoke_finalizer_case("SpinProbe");
    const auto* compute = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "Compute");
    int count = 100000;
    if (std::getenv("LEANCLR_THREAD_BENCH"))
        count = compute->invoker_type == metadata::RtInvokerType::Aot ? 80000000 : 2000000;
    auto run = [&]
    {
        const void* args[] = {&count};
        auto r = vm::Runtime::invoke_with_run_cctor(compute, nullptr, args);
        require(r.is_ok(), "Compute");
        return *reinterpret_cast<int32_t*>(r.unwrap() + 1);
    };
    int expected = run();
#ifdef HOTSPOT_AOT
    require(compute->invoker_type == metadata::RtInvokerType::Aot, "Compute must be AOT");
#else
    require(compute->interp_data->isolated_loop, "Compute must be isolated");
#endif
    using Clock = std::chrono::steady_clock;
    auto start = Clock::now();
    require(run() == expected && run() == expected, "serial result");
    auto middle = Clock::now();
    std::thread parallel(
        [&]
        {
            require(leanclr_attach_thread(), "parallel attach");
            require(run() == expected, "parallel result");
            require(leanclr_detach_thread(), "parallel detach");
        });
    require(run() == expected, "main result");
    leanclr_leave_execution();
    parallel.join();
    leanclr_enter_execution();
    auto end = Clock::now();
    std::printf("Compute %d serial %.3f ms parallel %.3f ms\n", count, std::chrono::duration<double, std::milli>(middle - start).count(),
                std::chrono::duration<double, std::milli>(end - middle).count());
    auto* heap = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "HeapWork");
    const int work = std::getenv("LEANCLR_THREAD_BENCH") ? (compute->invoker_type == metadata::RtInvokerType::Aot ? 8000000 : 1000000) : 5000;
    auto kernel = [&](const metadata::RtMethodInfo* method)
    {
        const void* args[] = {&work};
        auto result = vm::Runtime::invoke_with_run_cctor(method, nullptr, args);
        require(result.is_ok(), "heap invocation");
        return *reinterpret_cast<int32_t*>(result.unwrap() + 1);
    };
    auto* prefix = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), "LocalHeapWork");
    require(kernel(prefix) == work - 1, "allocation prologue");
#ifdef HOTSPOT_AOT
    require(prefix->invoker_type == metadata::RtInvokerType::Aot, "AOT prologue");
#else
    require(prefix->interp_data->heap_deferred, "interpreter prologue");
#endif
    int check = kernel(compute);
    require(kernel(heap) == check, "heap warmup");
    start = Clock::now();
    require(kernel(heap) == check && kernel(heap) == check, "heap serial");
    middle = Clock::now();
    std::thread concurrent(
        [&]
        {
            require(leanclr_attach_thread(), "heap attach");
            require(kernel(heap) == check, "heap worker");
            require(leanclr_detach_thread(), "heap detach");
        });
    require(kernel(heap) == check, "heap owner");
    leanclr_leave_execution();
    concurrent.join();
    leanclr_enter_execution();
    end = Clock::now();
    std::printf("Heap %d serial %.3f ms parallel %.3f ms\n", work, std::chrono::duration<double, std::milli>(middle - start).count(),
                std::chrono::duration<double, std::milli>(end - middle).count());
    const void* native_args[] = {&count};
    auto boxed = vm::Runtime::invoke_with_run_cctor(compute, nullptr, native_args);
    require(boxed.is_ok(), "native box");
    auto handle = leanclr_retain_object(boxed.unwrap());
    require(handle != nullptr, "strong handle");
    require(leanclr_leave_execution(), "owner leaves");
    std::thread host(
        [&]
        {
            require(leanclr_attach_thread(), "attach");
            require(leanclr_leave_execution(), "native wait");
            require(leanclr_enter_execution(), "callback");
            invoke_finalizer_case("VerifyFinalizerReleased");
            gc::GarbageCollector::collect();
            require(leanclr_detach_thread(), "detach");
        });
    host.join();
    require(leanclr_enter_execution(), "owner reenters");
    auto* kept = static_cast<vm::RtObject*>(leanclr_handle_target(handle));
    require(kept && *reinterpret_cast<int32_t*>(kept + 1) == expected, "host root survives");
    leanclr_release_handle(handle);
    {
        const bool bench = std::getenv("LEANCLR_THREAD_BENCH") != nullptr;
        const int samples = bench ? 100 : 8;
        if (bench)
            invoke_finalizer_case("PrepareLiveSet");
        gc::GarbageCollector::collect();
        double ms[100];
        for (int i = 0; i < samples; ++i)
        {
            auto before = Clock::now();
            gc::GarbageCollector::collect();
            ms[i] = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
        }
        // Owner plus three mutators. Measure from requesting exclusive
        // execution until releasing it, including all safe-point waits.
        std::thread workers[3];
        std::atomic<int> ready{0};
        std::atomic<bool> stop{false};
        for (auto& worker : workers)
            worker = std::thread(
                [&]
                {
                    require(leanclr_attach_thread(), "collector load attach");
                    ++ready;
                    do
                    {
                        require(kernel(heap) == check, "collector load result");
                    } while (!stop.load());
                    require(leanclr_detach_thread(), "collector load detach");
                });
        leanclr_leave_execution();
        while (ready.load() != 3)
            std::this_thread::yield();
        double wait[100], pause[100];
        for (int i = 0; i < samples; ++i)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            auto before = Clock::now();
            leanclr_enter_execution();
            auto acquired = Clock::now();
            gc::GarbageCollector::collect();
            leanclr_leave_execution();
            wait[i] = std::chrono::duration<double, std::milli>(acquired - before).count();
            pause[i] = std::chrono::duration<double, std::milli>(Clock::now() - before).count();
        }
#if LEANCLR_GC_MARK_SWEEP
        double slice_wait[100], slice_pause[100];
        for (int i = 0; i < samples; ++i)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(200));
            auto request = Clock::now();
            leanclr_enter_execution();
            auto acquired = Clock::now();
            if (!vm::GC::is_incremental())
                require(leanclr_gc_begin(0), "contended begin");
            else
                require(leanclr_gc_step(100000, 1024) >= 0, "contended slice");
            leanclr_leave_execution();
            slice_wait[i] = std::chrono::duration<double, std::milli>(acquired - request).count();
            slice_pause[i] = std::chrono::duration<double, std::milli>(Clock::now() - request).count();
        }
        if (bench)
        {
            std::sort(slice_wait, slice_wait + 100);
            std::sort(slice_pause, slice_pause + 100);
            std::printf("SliceGC wait99 %.4f total99 %.4f max %.4f ms\n", slice_wait[98], slice_pause[98], slice_pause[99]);
        }
#endif
        stop = true;
        for (auto& worker : workers)
            worker.join();
        leanclr_enter_execution();
        if (bench)
        {
            std::sort(wait, wait + 100);
            std::sort(pause, pause + 100);
            std::printf("RequestGC wait99 %.3f total99 %.3f max %.3f ms\n", wait[98], pause[98], pause[99]);
            std::sort(ms, ms + 100);
            std::printf("FullGC used %lld p50 %.3f p99 %.3f max %.3f ms\n", static_cast<long long>(gc::GarbageCollector::get_used_size()), ms[49], ms[98],
                        ms[99]);
        }
    }
#endif
#if LEANCLR_GC_MARK_SWEEP
    using Heap = gc::MarkSweepHeap;
    while (Heap::incremental_active())
        leanclr_gc_step(0, 4096);
    auto before = Heap::incremental_fallbacks();
    require(Heap::begin_incremental(1), "tiny budget");
    require(Heap::step_incremental(0, 1) == 3, "scratch fallback");
    require(Heap::begin_incremental(), "begin pressure test");
    gc::GcPressure::record_external(16 * 1024 * 1024);
    require(Heap::step_incremental(1, 1) == 3, "pressure fallback");
    require(Heap::incremental_fallbacks() == before + 2, "fallback counter");
    require(Heap::begin_incremental(), "begin sliced collection");
    int slices = 0;
    while (Heap::incremental_active())
    {
        require(++slices < 100000, "bounded progress");
        require(Heap::step_incremental(10000, 128) != 3, "unexpected fallback");
    }
    invoke_finalizer_case("PrepareSlices");
    auto method_for = [&](const char* name)
    {
        auto* m = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), name);
        require(m != nullptr, name);
        return m;
    };
    auto run_gc_case = [](const metadata::RtMethodInfo* m) { require(vm::Runtime::invoke_with_run_cctor(m, nullptr, nullptr).is_ok(), m->name); };
    auto* mutate = method_for("MutateSlice");
    auto* native_value = method_for("NativeGcValue");
    auto native_array = vm::Runtime::invoke_with_run_cctor(method_for("NativeGcTarget"), nullptr, nullptr);
    require(native_array.is_ok(), "native target");
    auto* target = leanclr_retain_object(native_array.unwrap());
    require(target != nullptr, "native array root");
#ifdef HOTSPOT_AOT
    require(mutate->invoker_type == metadata::RtInvokerType::Aot, "AOT slice mutation");
#endif
    require(leanclr_gc_begin(0) && !leanclr_gc_begin(0), "single active cycle");
    bool sweep = false;
    for (unsigned i = 0;; ++i)
    {
        require(i < 2000, "mutation convergence");
        auto state = leanclr_gc_step(0, 128);
        if (state == 0)
            break;
        require(state == 1 || state == 2, "mutation fallback");
        if (!sweep && state == 2)
            invoke_finalizer_case("SnapshotCommit");
        sweep |= state == 2;
        run_gc_case(mutate);
        auto leaf = vm::Runtime::invoke_with_run_cctor(native_value, nullptr, nullptr);
        require(leaf.is_ok(), "native GC value");
        auto* array = static_cast<vm::RtArray*>(leanclr_handle_target(target));
        vm::Array::get_array_data_start_as<vm::RtObject*>(array)[123] = leaf.unwrap();
    }
    leanclr_release_handle(target);
    require(sweep && Heap::incremental_fallbacks() == before + 2, "completed sweep");
    invoke_finalizer_case("VerifySlices");
    Heap::collect();
    invoke_finalizer_case("VerifySlices");

    auto drain = []
    {
        require(leanclr_gc_begin(0), "begin finalizer cycle");
        for (int i = 0; i < 10000; ++i)
        {
            auto status = leanclr_gc_step(100000, 256);
            if (!status)
                return;
            require(status == 1 || status == 2, "finalizer fallback");
        }
        require(false, "finalizer cycle timeout");
    };
    invoke_finalizer_case("PrepareFinalizerArray");
    drain();
    invoke_finalizer_case("VerifyFinalizerAlive");
    invoke_finalizer_case("ReleaseGC");
    drain();
    drain();
    invoke_finalizer_case("VerifyFinalizerReleased");

    if (const char* duration = std::getenv("LEANCLR_SOAK_SECONDS"))
    {
        using Clock = std::chrono::steady_clock;
        char* last = nullptr;
        const auto seconds = std::strtol(duration, &last, 10);
        require(*duration && !*last && seconds > 0 && seconds <= 7 * 86400, "invalid soak duration");
        const char* mode = std::getenv("LEANCLR_SOAK_GC");
        require(mode && (std::strcmp(mode, "full") == 0 || std::strcmp(mode, "incremental") == 0), "invalid soak GC");
        const bool incremental = std::strcmp(mode, "incremental") == 0;
        vm::GC::set_mode(gc::GCMode::MANUAL);
        auto start = Clock::now();
        auto deadline = start + std::chrono::seconds(seconds);
        auto checkpoint = start;
        uint64_t cycles = 0;
        auto seed = uint32_t{0x4fa91f27};
        auto named = [&](const char* name) { run_gc_case(method_for(name)); };
        auto* graph = method_for("Graph");
        auto* prepare = method_for("PrepareSlices");
        auto* check_weak = method_for("CheckWeak");
        auto* snapshot = method_for("SnapshotCommit");
        auto* verify = method_for("VerifySlices");
        int64_t warm_heap = 0;
        int64_t warm_rss = 0;
        const auto fallback_start = Heap::incremental_fallbacks();
        for (;;)
        {
            run_gc_case(graph);
            run_gc_case(prepare);
            auto array = vm::Runtime::invoke_with_run_cctor(method_for("NativeGcTarget"), nullptr, nullptr);
            require(array.is_ok(), "soak array");
            auto* handle = leanclr_retain_object(array.unwrap());
            require(handle != nullptr, "soak root");
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            bool copied = false;
            auto update = [&]
            {
                run_gc_case(mutate);
                auto leaf = vm::Runtime::invoke_with_run_cctor(native_value, nullptr, nullptr);
                require(leaf.is_ok(), "soak native mutation");
                auto* array = static_cast<vm::RtArray*>(leanclr_handle_target(handle));
                vm::Array::get_array_data_start_as<vm::RtObject*>(array)[123] = leaf.unwrap();
            };
            for (unsigned i = 0; i < 3; ++i)
                update();
            if (incremental)
            {
                require(leanclr_gc_begin(0), "start soak cycle");
                for (unsigned slice = 0; Heap::incremental_active(); ++slice)
                {
                    require(slice < 4096, "soak GC convergence");
                    const auto state = leanclr_gc_step(100000, 256 + seed % 2048);
                    require(state >= 0 && state != 3, "unexpected soak fallback");
                    if (!copied && state == 2)
                    {
                        run_gc_case(snapshot);
                        copied = true;
                    }
                    if (state)
                        update();
                }
                require(copied, "incremental cycle must commit");
            }
            else
            {
                run_gc_case(snapshot);
                Heap::collect();
            }
            run_gc_case(verify);
            leanclr_release_handle(handle);
            ++cycles;
            const auto now = Clock::now();
            if (cycles == 1 || now >= checkpoint || now >= deadline)
            {
                // Network and thread-pool workloads run at each checkpoint.
                named("Services");
#ifndef __EMSCRIPTEN__
                named("SocketProbe");
                named("DatagramProbe");
                named("HttpProbe");
#endif
                Heap::collect();
                Heap::collect();
                run_gc_case(check_weak);
                const auto used = Heap::get_used_size();
                int64_t rss = 0;
                host::Services::query_integer(host::IntegerQuery::WorkingSet, &rss);
                const auto elapsed = std::chrono::duration<double>(now - start).count();
                if (!warm_heap || elapsed < 30)
                {
                    warm_heap = std::max(warm_heap, used);
                    warm_rss = std::max(warm_rss, rss);
                }
                require(used <= warm_heap + 4 * 1024 * 1024, "soak managed heap growth");
                require(!rss || rss <= warm_rss + 64 * 1024 * 1024, "soak process memory growth");
                require(vm::workers == unsigned(vm::timer_scheduler != nullptr), "soak leaked managed worker");
                std::printf("SOAK %s elapsed %.3f cycles %llu heap %lld rss %lld fallbacks %llu\n", mode, elapsed, static_cast<unsigned long long>(cycles),
                            static_cast<long long>(used), static_cast<long long>(rss),
                            static_cast<unsigned long long>(Heap::incremental_fallbacks() - fallback_start));
                checkpoint = now + std::chrono::seconds(10);
            }
            if (now >= deadline)
                break;
        }
    }
    if (const char* mode = std::getenv("LEANCLR_GC_BENCH"))
    {
        using Clock = std::chrono::steady_clock;
        bool sliced = std::strcmp(mode, "inc") == 0;
        require(sliced || std::strcmp(mode, "full") == 0, "invalid GC benchmark mode");
        vm::GC::set_mode(gc::GCMode::MANUAL);
        gc::GcPressure::set_config({512 * 1024, 8 * 1024 * 1024});
        invoke_finalizer_case("PrepareGcBench");
        auto* batch = method_for("GcBenchBatch");
#ifdef HOTSPOT_AOT
        require(batch->invoker_type == metadata::RtInvokerType::Aot, "AOT benchmark");
#endif
        run_gc_case(batch);
        Heap::collect();
        constexpr int cycles = 100, batches = 128;
        std::vector<double> pauses, worst;
        pauses.reserve(cycles * 256);
        worst.reserve(cycles);
        int64_t peak = 0;
        uint64_t scratch = 0;
        auto initial = Heap::incremental_fallbacks();
        uint64_t remark[cycles]{}, weak[cycles]{};
        double total = 0;
        auto begin = Clock::now();
        for (int c = 0; c < cycles; ++c)
        {
            double longest = 0;
            auto measure = [&](auto action)
            {
                auto t = Clock::now();
                action();
                double ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
                pauses.push_back(ms);
                total += ms;
                longest = std::max(longest, ms);
            };
            if (sliced)
                measure([&] { require(leanclr_gc_begin(0), "bench start"); });
            for (int i = 0; i < batches || Heap::incremental_active(); ++i)
            {
                require(i < 10000, "bench progress");
                if (i < batches)
                    run_gc_case(batch);
                peak = std::max(peak, Heap::get_used_size());
                if (Heap::incremental_active())
                    measure([&] { require(leanclr_gc_step(0, 2048) >= 0, "bench step"); });
            }
            if (!sliced)
                measure([&] { Heap::collect(); });
            if (sliced)
                scratch = std::max(scratch, Heap::incremental_peak());
            if (sliced)
                Heap::phase_times(remark[c], weak[c]);
            worst.push_back(longest);
        }
        double sec = std::chrono::duration<double>(Clock::now() - begin).count();
        int64_t rss = 0;
        host::Services::query_integer(host::IntegerQuery::PeakWorkingSet, &rss);
        std::sort(pauses.begin(), pauses.end());
        std::sort(worst.begin(), worst.end());
        auto pct = [&](size_t p) { return pauses[(pauses.size() * p + 99) / 100 - 1]; };
        std::printf("GCbench %s samples %zu p50 %.4f p95 %.4f p99 %.4f max %.4f cycle99 %.4f gc_ms %.3f updates_s %.0f managed %lld scratch %llu rss %lld "
                    "fallback %llu\n",
                    mode, pauses.size(), pct(50), pct(95), pct(99), pauses.back(), worst[98], total, cycles * batches * 32 / sec, (long long)peak,
                    (unsigned long long)scratch, (long long)rss, (unsigned long long)(Heap::incremental_fallbacks() - initial));
        std::sort(remark, remark + cycles);
        std::sort(weak, weak + cycles);
        if (sliced)
            std::printf("GCphases remark99 %.4f weak99 %.4f ms\n", remark[98] * 1e-6, weak[98] * 1e-6);
        invoke_finalizer_case("VerifyGcBench");
    }
#endif
    vm::Runtime::shutdown();
    require(vm::Runtime::get_state() == vm::Runtime::State::Stopped, "shutdown services");
    return 0;
}
