#pragma once

#include "gc/gc_alloc_site.h"
#include "gc/gc_common.h"
#include "gc/gc_pressure.h"
#include "metadata/rt_metadata.h"
#include "vm/rt_managed_types.h"

#if LEANCLR_GC_MARK_SWEEP

namespace leanclr
{
namespace gc
{
class SmallHeapArena;

// Mark-sweep heap (active when LEANCLR_GC_MARK_SWEEP is defined).
class MarkSweepHeap
{
  public:
    struct Config
    {
        GCMode mode;
        GcPressureConfig pressure_config;
    };

    static void initialize(const Config& config);
    static void collect();
#if defined(LEANCLR_EXECUTION_FULL)
    static bool begin_incremental(size_t scratch_limit = 0);
    static int step_incremental(uint64_t ns, uint32_t units);
    static bool incremental_active();
    static uint64_t incremental_fallbacks();
    static uint64_t incremental_peak();
    static void phase_times(uint64_t& remark, uint64_t& weak);
#endif
    static bool maybe_collect();
    static bool should_collect(bool force);

    static int64_t get_used_size();
    static int64_t get_heap_size();
    static int32_t get_collection_count();

    static void set_gc_mode(GCMode mode);

    static void write_barrier(vm::RtObject** obj_ref_location, vm::RtObject* new_obj)
    {
        *obj_ref_location = new_obj;
    }

    static bool has_strict_wbarriers()
    {
        return false;
    }

    static vm::RtObject* allocate_object(const metadata::RtClass* klass, size_t size, const GcAllocSite& site);
    static vm::RtObject* allocate_object(const metadata::RtClass* klass, size_t size);
    static vm::RtObject* allocate_array(const metadata::RtClass* arrClass, size_t totalBytes, const GcAllocSite& site);
    static vm::RtObject* allocate_array(const metadata::RtClass* arrClass, size_t totalBytes);

  public:
#if LEANCLR_GC_MARK_SWEEP
    static bool is_allocated_object(const vm::RtObject* obj);
    static vm::RtObject* find_object_containing(const void* ptr);
    static bool register_arena(void* start, size_t size, SmallHeapArena* arena);
    static void unregister_arena(void* start);
#endif
};

} // namespace gc
} // namespace leanclr

#endif // LEANCLR_GC_MARK_SWEEP
