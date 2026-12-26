#include "host/services.h"
#include "gc/garbage_collector.h"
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
#include "public/diagnostics.h"
#include "interp/instruction_passes.h"
#include "interp/interpreter.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

using namespace leanclr;
#ifdef BENCH_AOT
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
        std::exit(1);
    }
}

int main(int argc, char** argv)
{
    require(argc >= 5 && argc <= 7, "Usage: il-host managed-dir method iterations seed [--no-passes|counters|stack|instrument|events] [trace]");
    LeanclrDiagConfig config{};
    config.size = sizeof(config);
    config.version = LEANCLR_DIAG_VERSION;
    if (argc == 6 && std::strcmp(argv[5], "--no-passes") == 0)
        interp::InstructionPasses::enabled = 0;
    else if (argc > 5)
    {
        if (std::strcmp(argv[5], "counters") == 0)
            config.mode = LEANCLR_DIAG_COUNTERS;
        else if (std::strcmp(argv[5], "stack") == 0)
            config.mode = LEANCLR_DIAG_STACK;
        else if (std::strcmp(argv[5], "instrument") == 0)
            config.mode = LEANCLR_DIAG_INSTRUMENT;
        else if (std::strcmp(argv[5], "events") == 0)
        {
            config.mode = LEANCLR_DIAG_INSTRUMENT;
            config.flags = LEANCLR_DIAG_EVENTS;
            config.max_records = 16384;
        }
        else
            require(false, "Unknown mode");
    }
    library_path = argv[1];
    int n = std::atoi(argv[3]);
    uint32_t seed = static_cast<uint32_t>(std::strtoul(argv[4], nullptr, 10));
    require(n > 0, "Positive iteration count required");
    require(host::Services::set_file_loader(load), "Set loader");
#ifdef BENCH_AOT
    vm::Settings::set_aot_modules_data(&g_aot_modules_data);
#endif
    require(vm::Runtime::initialize().is_ok(), "Initialize runtime");
    auto assembly = vm::Assembly::load_by_name("AotBaseline");
    require(assembly.is_ok(), "Load assembly");
    auto type = assembly.unwrap()->mod->get_class_by_name("Benchmarks", false, false);
    require(type.is_ok() && type.unwrap(), "Find type");
    require(vm::Class::initialize_all(type.unwrap()).is_ok(), "Initialize type");
    const auto* method = vm::Method::find_matched_method_in_class_by_name(type.unwrap(), argv[2]);
    require(method != nullptr, "Find method");
    bool aot = method->invoker_type == metadata::RtInvokerType::Aot;
#ifndef BENCH_AOT
    require(!aot, "Interpreter host unexpectedly registered AOT");
#endif
    auto cold_start = std::chrono::steady_clock::now();
    if (!aot && !method->interp_data)
        require(interp::Interpreter::init_interpreter_method(method).is_ok(), "Translate entry");
    auto cold_end = std::chrono::steady_clock::now();
    int warm_n = n < 16384 ? n : 16384;
    const void* warm_args[] = {&warm_n, &seed};
    int one = 1;
    const void* first_args[] = {&one, &seed};
    auto first_start = std::chrono::steady_clock::now();
    require(vm::Runtime::invoke_with_run_cctor(method, nullptr, first_args).is_ok(), "First call");
    auto first_end = std::chrono::steady_clock::now();
    for (int w = 0; w < 3; ++w)
        require(vm::Runtime::invoke_with_run_cctor(method, nullptr, warm_args).is_ok(), "Warmup");
    const void* args[] = {&n, &seed};
    uint32_t session = 0;
    LeanclrDiagCounters stats{};
    if (config.mode)
    {
        require(leanclr_diag_start(&config, &session) == 0, "Start diagnostics");
        require(leanclr_diag_begin_frame(session, 1) == 0, "Begin frame");
    }
    const int before_gc = gc::GarbageCollector::get_collection_count();
    const int64_t before_bytes = gc::GarbageCollector::get_used_size();
    auto start = std::chrono::steady_clock::now();
    auto result = vm::Runtime::invoke_with_run_cctor(method, nullptr, args);
    auto end = std::chrono::steady_clock::now();
    if (session)
    {
        require(leanclr_diag_end_frame(session, 1) == 0 && leanclr_diag_stop(session) == 0, "Stop diagnostics");
        require(leanclr_diag_get_counters(session, &stats) == 0 && stats.partial == 0 && stats.calls == stats.completed + stats.errors, "Unbalanced frames");
        if (argc == 7)
        {
            std::ofstream trace(argv[6], std::ios::binary);
            LeanclrDiagPage page;
            int32_t status;
            while ((status = leanclr_diag_read(session, &page)) == 0)
                trace.write(reinterpret_cast<const char*>(&page), sizeof(page.header) + page.header.count * sizeof(LeanclrDiagRecord));
            trace.close();
            require(trace.good() && status == LEANCLR_DIAG_EMPTY, "Drain trace");
        }
        require(leanclr_diag_release(session) == 0, "Release diagnostics");
    }
    require(result.is_ok() && result.unwrap(), "Invoke benchmark");
    uint32_t checksum = *reinterpret_cast<const uint32_t*>(result.unwrap() + 1);
    double ns = std::chrono::duration<double, std::nano>(end - start).count() / n;
    std::printf("{\"workload\":\"%s\",\"iterations\":%d,\"checksum\":\"%u\",\"ns_per_op\":%.6f,\"entry\":\"%s\",\"interpreted_ir\":%s,\"gc_count_delta\":%d,"
                "\"used_bytes_delta\":%lld,\"ir_bytes\":%u,\"translate_ns\":%lld,\"first_ns\":%lld,"
                "\"session_bytes\":%u,\"calls\":%llu,\"errors\":%llu,\"handoffs\":%llu,\"dropped\":%llu,\"alloc\":%llu,\"peak_depth\":%u,\"nodes\":%u}\n",
                argv[2], n, checksum, ns, aot ? "aot" : "interpreter", method->interp_data ? "true" : "false",
                gc::GarbageCollector::get_collection_count() - before_gc, static_cast<long long>(gc::GarbageCollector::get_used_size() - before_bytes),
                method->interp_data ? method->interp_data->code_size : 0u,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(cold_end - cold_start).count()),
                static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(first_end - first_start).count()), stats.session_bytes,
                static_cast<unsigned long long>(stats.calls), static_cast<unsigned long long>(stats.errors), static_cast<unsigned long long>(stats.handoffs),
                static_cast<unsigned long long>(stats.dropped), static_cast<unsigned long long>(stats.allocated_bytes), stats.peak_depth, stats.nodes);
    return 0;
}
