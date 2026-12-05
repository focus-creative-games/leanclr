#include "gc/gc_roots.h"

#include <cassert>

#include "utils/rt_vector.h"
#include "vm/class.h"
#include "vm/field.h"
#include "vm/gchandle.h"
#include "gc/obj_scanner.h"

#include <unordered_set>
#include "vm/rt_array.h"
#include "vm/appdomain.h"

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

// The registry itself is weak. Both the array and the key must be
// reachable before the value can extend the transitive closure.
static std::unordered_set<vm::RtArray*> ephemerons;

void GcRoots::register_ephemerons(vm::RtObject* array)
{
    auto* a = reinterpret_cast<vm::RtArray*>(array);
    if (a && vm::Array::get_array_element_size(a) == 2 * sizeof(void*))
        ephemerons.insert(a);
}

bool GcRoots::is_ephemeron_array(vm::RtArray* array)
{
    return !ephemerons.empty() && ephemerons.count(array) != 0;
}

void GcRoots::trace_ephemerons(GCAliveObjectBitmap& live, bool clear)
{
    if (ephemerons.empty())
        return;
    auto* tombstone = vm::AppDomain::get_ephemeron_tombstone();
    GcMarkContext ctx(live);
    bool more;
    do
    {
        more = false;
        for (auto* array : ephemerons)
        {
            if (!live.is_marked(reinterpret_cast<vm::RtObject*>(array)))
                continue;
            auto** pair = vm::Array::get_array_data_start_as<vm::RtObject*>(array);
            for (int i = 0; i < array->length; ++i, pair += 2)
            {
                if (pair[0] && pair[0] != tombstone && live.is_marked(pair[0]) && pair[1] && !live.is_marked(pair[1]))
                {
                    ctx.scanner.visit_object(pair[1]);
                    more = true;
                }
            }
        }
        ctx.scanner.finish_visit();
    } while (more);
    if (!clear)
        return;
    for (auto it = ephemerons.begin(); it != ephemerons.end();)
    {
        auto* array = *it;
        if (!live.is_marked(reinterpret_cast<vm::RtObject*>(array)))
        {
            it = ephemerons.erase(it);
            continue;
        }
        ++it;
        auto** pair = vm::Array::get_array_data_start_as<vm::RtObject*>(array);
        for (int i = 0; i < array->length; ++i, pair += 2)
        {
            if (pair[0] && !live.is_marked(pair[0]))
            {
                pair[0] = tombstone;
                pair[1] = nullptr;
            }
        }
    }
}

void GcRoots::foreach_root(GCAliveObjectBitmap& alive_object_bitmap)
{
    GcMarkContext ctx(alive_object_bitmap);
    foreach_root(ctx.scanner);
}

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
