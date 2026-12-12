#include "gc/gc_roots.h"

#include <cassert>

#include "utils/rt_vector.h"
#include "vm/class.h"
#include "vm/field.h"
#include "vm/gchandle.h"
#include "gc/obj_scanner.h"

namespace leanclr
{
namespace gc
{

static utils::Vector<vm::RtObject**> s_registered_slots;
static utils::Vector<GcVisitObjectRootsScan> s_visit_object_roots;

void GcRoots::register_slot(vm::RtObject** slot)
{
    s_registered_slots.push_back(slot);
}

void GcRoots::unregister_slot(vm::RtObject** slot)
{
    for (size_t i = 0; i < s_registered_slots.size(); ++i)
    {
        if (s_registered_slots[i] == slot)
        {
            s_registered_slots[i] = s_registered_slots[s_registered_slots.size() - 1];
            s_registered_slots.pop_back();
            return;
        }
    }
}

void GcRoots::register_visit_object_roots(GcVisitObjectRootsScan scan)
{
    s_visit_object_roots.push_back(scan);
}

struct GcMarkContext
{
    GCAliveObjectBitmap& alive_object_bitmap;
    ObjScanner scanner;

    static bool visit(vm::RtObject* obj, void* userdata)
    {
        auto* ctx = static_cast<GcMarkContext*>(userdata);
        return ctx->alive_object_bitmap.mark(obj);
    }

    explicit GcMarkContext(GCAliveObjectBitmap& alive_object_bitmap) : alive_object_bitmap(alive_object_bitmap), scanner(visit, this)
    {
    }
};

static void on_visit_object(vm::RtObject* obj, void* userdata)
{
    static_cast<ObjScanner*>(userdata)->visit_object(obj);
}

void GcRoots::foreach_root(GCAliveObjectBitmap& alive_object_bitmap)
{
    GcMarkContext ctx(alive_object_bitmap);
    foreach_root(ctx.scanner);
#if LEANCLR_BCL_CORECLR_NET10
    trace_dependent_handles(alive_object_bitmap);
#endif
}

#if LEANCLR_BCL_CORECLR_NET10
void GcRoots::trace_dependent_handles(GCAliveObjectBitmap& alive_object_bitmap)
{
    GcMarkContext ctx(alive_object_bitmap);
    while (vm::GCHandle::visit_dependent_handles(
        [](vm::RtObject* key, void* context) { return static_cast<GcMarkContext*>(context)->alive_object_bitmap.is_marked(key); },
        [](vm::RtObject* value, void* context) { static_cast<GcMarkContext*>(context)->scanner.visit_object(value); }, &ctx))
    {
        ctx.scanner.finish_visit();
    }
}
#endif

void GcRoots::foreach_root(ObjScanner& scanner)
{
    for (GcVisitObjectRootsScan visit : s_visit_object_roots)
    {
        visit(on_visit_object, &scanner);
    }
    for (size_t i = 0; i < s_registered_slots.size(); ++i)
    {
        vm::RtObject* obj = *s_registered_slots[i];
        if (obj != nullptr)
        {
            on_visit_object(obj, &scanner);
        }
    }
    vm::GCHandle::foreach_strong_handles(on_visit_object, &scanner);
    scanner.visit_all_classes_static_data();
    scanner.finish_visit();
}

} // namespace gc
} // namespace leanclr
