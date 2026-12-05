#include "host/services.h"
#include "gc/gc_finalizer.h"

#include "gc/obj_scanner.h"
#include "gc/gc_roots.h"
#include <algorithm>
#include "vm/execution.h"
#include "utils/scope_guard.h"
#include "utils/hashmap.h"
#include "utils/rt_vector.h"
#include "vm/class.h"
#include "vm/method.h"
#include "vm/runtime.h"
#include "interp/interp_defs.h"

namespace leanclr
{
namespace gc
{

enum class FinalizerRegState : uint8_t
{
    Active,
    Suppressed,
    Finalized,
};

static utils::HashMap<vm::RtObject*, FinalizerRegState>& get_s_registry()
{
    static utils::HashMap<vm::RtObject*, FinalizerRegState> value;
    return value;
}

static utils::Vector<vm::RtObject*> s_freachable;

struct PromoteScanContext
{
    GCAliveObjectBitmap* alive_bitmap;

    static bool visit(vm::RtObject* obj, void* userdata)
    {
        auto* ctx = static_cast<PromoteScanContext*>(userdata);
        return ctx->alive_bitmap->mark(obj);
    }
};

void GcFinalizer::on_object_allocated(vm::RtObject* obj)
{
    assert(obj != nullptr);
    if (!vm::Class::has_finalizer(obj->klass))
    {
        return;
    }
    get_s_registry()[obj] = FinalizerRegState::Active;
}

void GcFinalizer::promote_unreachable(GCAliveObjectBitmap& alive_bitmap)
{
    assert(s_freachable.empty());
    PromoteScanContext ctx{&alive_bitmap};
    ObjScanner scanner(PromoteScanContext::visit, &ctx);
    for (auto& entry : get_s_registry())
    {
        vm::RtObject* obj = entry.first;
        if (entry.second != FinalizerRegState::Active)
        {
            continue;
        }
        if (alive_bitmap.is_marked(obj))
        {
            continue;
        }

        s_freachable.push_back(obj);
        scanner.visit_object(obj);
    }
    scanner.finish_visit();
}

void GcFinalizer::run_pending_finalizers()
{
    if (s_freachable.empty())
    {
        return;
    }

    utils::Vector<vm::RtObject*> pending(s_freachable);
    s_freachable.clear();

    // Managed finalizers can block, yield or collect recursively.
    struct Batch
    {
        utils::Vector<vm::RtObject*>* items;
        vm::RtException* saved;
    };

    static std::vector<Batch*> active;
    static bool registered = false;
    if (!registered)
    {
        GcRoots::register_visit_object_roots(
            [](GcVisitObjectRoot visit, void* data)
            {
                for (auto* batch : active)
                {
                    visit(reinterpret_cast<vm::RtObject*>(batch->saved), data);
                    for (auto* obj : *batch->items)
                        visit(obj, data);
                }
            });
        registered = true;
    }
    Batch batch{&pending, vm::context.exception};
    active.push_back(&batch);
    auto cleanup = utils::make_scope_exit(
        [&]
        {
            active.erase(std::find(active.begin(), active.end(), &batch));
            vm::context.exception = batch.saved;
        });
    for (vm::RtObject* obj : pending)
    {
        auto it = get_s_registry().find(obj);
        if (it == get_s_registry().end() || it->second != FinalizerRegState::Active)
        {
            continue;
        }

        it->second = FinalizerRegState::Finalized;

        assert(vm::Class::has_finalizer(obj->klass));

        const metadata::RtMethodInfo* finalizer = vm::Class::get_finalizer(obj->klass);
        // Class::get_finalizer already selected the implementation on this
        // object's vtable. Do not dispatch the inherited override again.
        interp::RtStackObject receiver{};
        receiver.obj = obj;
        auto ret = vm::Runtime::invoke_stackobject_arguments_without_run_cctor(finalizer, &receiver, nullptr);
        if (ret.is_err())
        {
            host::Services::logf(host::LogLevel::Error, "Failed to invoke finalizer, klass: %s.%s\n", obj->klass->namespaze, obj->klass->name);
        }
    }
}

void GcFinalizer::wait_for_pending_finalizers()
{
    run_pending_finalizers();
}

void GcFinalizer::suppress_finalize(vm::RtObject* obj)
{
    if (obj == nullptr)
    {
        return;
    }
    if (!vm::Class::has_finalizer(obj->klass))
    {
        return;
    }
    auto it = get_s_registry().find(obj);
    if (it != get_s_registry().end() && it->second == FinalizerRegState::Active)
    {
        it->second = FinalizerRegState::Suppressed;
    }
}

void GcFinalizer::reregister_for_finalize(vm::RtObject* obj)
{
    if (obj == nullptr)
    {
        return;
    }
    if (!vm::Class::has_finalizer(obj->klass))
    {
        return;
    }
    get_s_registry()[obj] = FinalizerRegState::Active;
}

void GcFinalizer::on_object_freed(vm::RtObject* obj)
{
    if (!vm::Class::has_finalizer(obj->klass))
    {
        return;
    }
    get_s_registry().erase(obj);
}

} // namespace gc
} // namespace leanclr
