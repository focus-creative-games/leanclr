#include "alloc/general_allocation.h"
#include "diagnostics/recorder.h"
#include "host/services.h"
#include "gc/gc_pressure.h"
#include "metadata/rt_metadata.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <thread>
using namespace leanclr;
using namespace leanclr::diagnostics;

#define CHECK(expr)                                                            \
    do                                                                         \
    {                                                                          \
        if (!(expr))                                                           \
        {                                                                      \
            std::fprintf(stderr, "Check failed: %s at %d\n", #expr, __LINE__); \
            std::abort();                                                      \
        }                                                                      \
    } while (0)
static int64_t clock_ns;
static bool deny;
static uint32_t attempts;
static alloc::MemoryCallbacks previous;
static uint32_t active_session;

static void* counted_calloc(size_t count, size_t size)
{
    ++attempts;
    return deny ? nullptr : previous.calloc(count, size);
}

static int64_t sample()
{
    LeanclrDiagCounters ignored;
    CHECK(leanclr_diag_get_counters(active_session, &ignored) != 0);
    return clock_ns;
}

// CoreCLR bindings can allocate during static initialization. Install the
// failure injector before that first allocation locks the callback table.
struct InstallCallbacks
{
    InstallCallbacks()
    {
        previous = alloc::GeneralAllocation::get_memory_callbacks();
        auto callbacks = previous;
        callbacks.calloc = counted_calloc;
        CHECK(alloc::GeneralAllocation::set_memory_callbacks(callbacks));
    }
};
#if defined(_MSC_VER)
#pragma init_seg(lib)
static InstallCallbacks install_callbacks;
#else
static InstallCallbacks install_callbacks __attribute__((init_priority(101)));
#endif

int main()
{
    host::ServiceCallbacks host_callbacks{};
    host_callbacks.monotonic_nanoseconds = sample;
    CHECK(host::Services::configure(host_callbacks));
    LeanclrDiagConfig config{sizeof(config), 1, LEANCLR_DIAG_INSTRUMENT, LEANCLR_DIAG_EVENTS, 4, 4, 32, 1};
    deny = true;
    CHECK(leanclr_diag_start(&config, &active_session) == LEANCLR_DIAG_OOM && !active);
    deny = false;
    CHECK(!leanclr_diag_start(&config, &active_session));
    auto id = active_session;
    static constexpr Body a{"fixture!root", 1, 2};
    static constexpr Body b{"fixture!child", 2, 2};
    std::thread worker(
        [&]
        {
            uint32_t other = 0;
            CHECK(!active && !enter_v1(nullptr, &a, LEANCLR_DIAG_AOT));
            CHECK(leanclr_diag_start(&config, &other) == LEANCLR_DIAG_BUSY);
            CHECK(leanclr_diag_stop(id) == LEANCLR_DIAG_INVALID);
            CHECK(leanclr_diag_release(id) == LEANCLR_DIAG_INVALID);
            shutdown();
        });
    worker.join();
    CHECK(active == id);
    auto baseline = attempts;
    deny = true;
    clock_ns = 10;
    auto root = enter_v1(nullptr, &a, LEANCLR_DIAG_AOT);
    site_v1(root, 12);
    gc::GcPressure::on_alloc(8);
    clock_ns = 20;
    auto child = enter_v1(nullptr, &b, LEANCLR_DIAG_AOT);
    CHECK(!handoff(root, 0));
    clock_ns = 23;
    CHECK(handoff(child, 15));
    LeanclrDiagFrame stack[2];
    uint32_t count;
    CHECK(leanclr_diag_get_stack(id, nullptr, 0, &count) == LEANCLR_DIAG_LIMIT && count == 2);
    CHECK(!leanclr_diag_get_stack(id, stack, 2, &count) && stack[1].backend == LEANCLR_DIAG_INTERP && stack[0].backend == LEANCLR_DIAG_AOT);
    gc::GcPressure::on_alloc(32);
    clock_ns = 30;
    leave_v1(child, LEANCLR_DIAG_ERROR);
    clock_ns = 50;
    leave_v1(root, LEANCLR_DIAG_SUCCESS);
    CHECK(!leanclr_diag_stop(id));
    LeanclrDiagPage page;
    CHECK(!leanclr_diag_read(id, &page));
    uint32_t nodes = 0;
    for (uint32_t i = 0; i < page.header.count; ++i)
    {
        const auto& r = page.records[i];
        if (r.kind == LEANCLR_DIAG_NODE)
        {
            ++nodes;
            if (r.id == 1)
                CHECK(!r.parent && r.values[3] == 40 && r.values[4] == 30 && r.values[5] == 40 && r.values[6] == 8);
            else
                CHECK(r.parent == 1 && r.detail == 12 && r.values[1] == 1 && r.values[3] == 10 && r.values[6] == 32);
        }
        if (r.kind == LEANCLR_DIAG_IDENTITY && r.id == 2)
            CHECK(r.values[2] == 1 && r.values[3] == 7);
    }
    CHECK(nodes == 2 && attempts == baseline);
    CHECK(!leanclr_diag_release(id));
    deny = false;
    config.max_depth = 2;
    config.max_nodes = 1;
    config.max_records = 1;
    CHECK(!leanclr_diag_start(&config, &id));
    clock_ns = 10;
    auto stale = enter_v1(nullptr, &a, LEANCLR_DIAG_AOT);
    auto middle = enter_v1(nullptr, &b, LEANCLR_DIAG_AOT);
    auto deep = enter_v1(nullptr, &a, LEANCLR_DIAG_AOT);
    CHECK(leanclr_diag_get_stack(id, stack, 2, &count) == LEANCLR_DIAG_LIMIT && count == 3);
    leave_v1(deep, 0);
    leave_v1(middle, 0);
    CHECK(!leanclr_diag_stop(id));
    LeanclrDiagCounters stats;
    CHECK(!leanclr_diag_get_counters(id, &stats));
    CHECK(stats.partial == 1 && stats.clock_errors && stats.dropped && stats.truncated == 1 && stats.unknown == 1 && stats.completed == 2);
    CHECK(!leanclr_diag_release(id));
    CHECK(!leanclr_diag_start(&config, &id));
    auto next = enter_v1(nullptr, &a, LEANCLR_DIAG_AOT);
    leave_v1(stale, 0);
    CHECK(!leanclr_diag_get_counters(id, &stats) && stats.depth == 1);
    leave_v1(next, 0);
    shutdown();
    CHECK(!leanclr_diag_get_counters(id, &stats) && !stats.recording && !stats.partial);
    CHECK(!leanclr_diag_release(id));
    // A shared body can be entered by multiple closed methods at the same site.
    using namespace leanclr::metadata;
    RtClass klass{};
    klass.name = "Test";
    RtTypeSig element{}, matrix{}, vector{};
    element.ele_type = RtElementType::I4;
    RtArrayType array{};
    array.ele_type = &element;
    array.rank = 2;
    matrix.ele_type = RtElementType::Array;
    matrix.data.array_type = &array;
    vector.ele_type = RtElementType::SZArray;
    vector.data.element_type = &element;
    const RtTypeSig* args[] = {&matrix, &vector};
    RtGenericInst inst[] = {{args, 1}, {args + 1, 1}};
    RtGenericMethod generic[2]{};
    RtMethodInfo methods[2]{};
    config.max_records = 16;
    config.max_nodes = 2;
    CHECK(!leanclr_diag_start(&config, &id));
    for (int i = 0; i < 2; ++i)
    {
        generic[i].generic_context.method_inst = &inst[i];
        methods[i].parent = &klass;
        methods[i].name = "Echo";
        methods[i].generic_method = &generic[i];
        leave_v1(enter_v1(methods + i, &b, LEANCLR_DIAG_AOT), LEANCLR_DIAG_SUCCESS);
    }
    CHECK(!leanclr_diag_stop(id) && !leanclr_diag_read(id, &page));
    uint32_t symbols = 0;
    for (uint32_t i = 0; i < page.header.count; ++i)
    {
        const auto& r = page.records[i];
        if (r.kind == LEANCLR_DIAG_SYMBOL)
        {
            CHECK(!std::strcmp(reinterpret_cast<const char*>(r.values), symbols ? "Test::Echo<Int32[]>" : "Test::Echo<Int32[,]>"));
            ++symbols;
        }
    }
    CHECK(symbols == 2 && !leanclr_diag_release(id));
    return 0;
}
