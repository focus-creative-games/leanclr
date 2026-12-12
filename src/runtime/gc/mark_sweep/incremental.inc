// Included by mark_sweep_heap.cpp. Access requires exclusive VM execution.
// No mutator accesses the journal, including shared-heap workers.
namespace
{
using Object = vm::RtObject;

struct Budget
{
    size_t limit, used = 0, peak = 0;
    bool failed = false;
};

// Stable, bounded pages avoid copying a growing frontier or journal in a slice.
template <class T, size_t N>
class Pages
{
    struct Page
    {
        Page* prev;
        size_t count;
        T items[N];
    };

    Page* head = nullptr;
    Budget& budget;

  public:
    explicit Pages(Budget& b) : budget(b)
    {
    }

    ~Pages()
    {
        while (head)
            drop();
    }

    void drop()
    {
        auto* last = head;
        head = head->prev;
        delete last;
        budget.used -= sizeof(Page);
    }

    bool empty() const
    {
        return !head || !head->count;
    }

    T* append()
    {
        if (budget.failed)
            return nullptr;
        if (!head || head->count == N)
        {
            Page* p = sizeof(Page) <= budget.limit - budget.used ? new (std::nothrow) Page : nullptr;
            if (!p)
            {
                budget.failed = true;
                return nullptr;
            }
            p->prev = head;
            p->count = 0;
            head = p;
            budget.used += sizeof(Page);
            if (budget.used > budget.peak)
                budget.peak = budget.used;
        }
        return &head->items[head->count++];
    }

    T pop()
    {
        T item = head->items[--head->count];
        if (!head->count && head->prev)
            drop();
        return item;
    }

    template <class F>
    void each(F fn)
    {
        for (auto* p = head; p; p = p->prev)
            for (size_t i = 0; i < p->count; ++i)
                fn(p->items[i]);
    }
};

constexpr size_t array_chunk = 128;

struct Work
{
    Object* object;
    size_t next;
};

struct Slot
{
    Object** address;
    Object* seen;
};

struct Dense
{
    Object** address;
    Object* seen[array_chunk];
};

using CycleClock = std::chrono::steady_clock;
static uint64_t remark_ns, weak_ns;

static uint64_t since(CycleClock::time_point from)
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(CycleClock::now() - from).count());
}

struct Cycle
{
    GCAliveObjectBitmap live;
    Budget budget;
    Pages<Work, 256> work{budget};
    Pages<Slot, 256> slots{budget};
    Pages<Dense, 4> dense{budget};
    size_t arenas[kSizeClassPoolCount]{};
    size_t pool = 0;
    unsigned remarks = 0;
    bool sweeping = false;

    explicit Cycle(size_t limit) : budget{limit}
    {
    }

    void push(Object* obj, size_t next = 0)
    {
        if (auto* w = work.append())
            *w = {obj, next};
    }

    void mark(Object* obj)
    {
        if (obj && live.mark(obj) && vm::Class::get_has_references(obj->klass))
            push(obj);
    }

    void roots()
    {
        ObjScanner scanner(
            [](Object* o, void* ctx)
            {
                static_cast<Cycle*>(ctx)->mark(o);
                return false; // queue only, never recurse
            },
            this);
        GcRoots::foreach_root(scanner);
    }

    void record(Object** addr)
    {
        if (auto* slot = slots.append())
        {
            *slot = {addr, *addr};
            mark(*addr);
        }
    }

    void fields(const metadata::RtClass* klass, uint8_t* base)
    {
        for (size_t w = 0; w < klass->gc_bitmap_word_count; ++w)
        {
            auto bits = klass->gc_bitmap[w];
            while (bits)
            {
                auto bit = w * vm::Class::kBitsPerWord + utils::MemOp::count_trailing_zeros_nonzero(bits);
                record(reinterpret_cast<Object**>(base + bit * sizeof(void*)));
                bits &= bits - 1;
            }
        }
    }

    unsigned scan()
    {
        auto item = work.pop();
        auto* klass = item.object->klass;
        if (!vm::Class::is_array_or_szarray(klass))
        {
            fields(klass, reinterpret_cast<uint8_t*>(item.object));
            return 1;
        }
        auto* a = static_cast<vm::RtArray*>(item.object);
        const size_t n = std::min(array_chunk, size_t(a->length) - item.next);
        if (item.next + n < size_t(a->length))
            push(a, item.next + n);
        if (vm::Class::is_reference_type(klass->element_class))
        {
            auto** ptr = vm::Array::get_array_data_start_as<Object*>(a) + item.next;
            if (n == array_chunk)
            {
                if (auto* block = dense.append())
                {
                    block->address = ptr;
                    std::memcpy(block->seen, ptr, sizeof(block->seen));
                    if (vm::Class::is_sealed(klass->element_class) && !vm::Class::get_has_references(klass->element_class))
                    {
                        for (auto* obj : block->seen)
                            if (obj)
                                live.mark(obj);
                    }
                    else
                    {
                        for (auto* obj : block->seen)
                            mark(obj);
                    }
                }
            }
            else
                for (size_t i = 0; i < n; ++i)
                    record(ptr + i);
        }
        else
        {
            auto* base = static_cast<uint8_t*>(vm::Array::get_array_data_start_as_ptr_void(a));
            size_t stride = vm::Array::get_array_element_size(a);
            for (size_t i = 0; i < n; ++i)
                fields(klass->element_class, base + (item.next + i) * stride - vm::RT_OBJECT_HEADER_SIZE);
        }
        return unsigned(n) + 1;
    }

    // Delayed insertion barrier. Every previously scanned strong edge is
    // either unchanged (target already marked) or shaded here. This includes
    // null slots, interior stores, bulk copies and raw native/AOT writes.
    // We can yield with a new frontier, but must revalidate before committing.
    void remark()
    {
        auto start = CycleClock::now();
        roots();
        slots.each(
            [&](Slot& s)
            {
                if (s.seen != *s.address)
                    mark(s.seen = *s.address);
            });
        dense.each(
            [&](Dense& d)
            {
                if (std::memcmp(d.address, d.seen, sizeof(d.seen)) != 0)
                    for (size_t i = 0; i < array_chunk; ++i)
                        if (d.seen[i] != d.address[i])
                            mark(d.seen[i] = d.address[i]);
            });
        ++remarks;
        // A steady stream of short-lived insertions can replenish the frontier at
        // every handoff. Close a small remaining frontier while the VM is still
        // exclusive, instead of repeatedly rescanning an unchanged journal.
        if (remarks >= 3)
        {
            unsigned work_done = 0;
            while (!work.empty() && !budget.failed && work_done < 512)
                work_done += scan();
        }
        remark_ns += since(start);
        if (!work.empty() || budget.failed)
            return;

        // Freeze candidates before touching weak handles. Never retain hash
        // iterators across allocation. Failure here can still restart full GC.
        for (auto* obj : get_s_big_object_arenas())
            if (!live.is_marked(obj))
                push(static_cast<Object*>(obj));
        if (budget.failed)
            return;
        for (size_t i = 0; i < kSizeClassPoolCount; ++i)
            if (auto* p = s_size_class_pools[i])
                arenas[i] = p->arena_count();
        start = CycleClock::now();
        GcRoots::trace_dependent_handles(live);
        vm::GCHandle::sweep_weak_handles(is_object_alive, &live, false);
        GcFinalizer::promote_unreachable(live);
        GcRoots::trace_dependent_handles(live);
        vm::GCHandle::sweep_weak_handles(is_object_alive, &live, true);
        weak_ns = since(start);
        sweeping = true;
    }

    unsigned sweep()
    {
        // Retire journal pages gradually. They are never read after commit.
        if (!slots.empty())
        {
            slots.drop();
            return 1;
        }
        if (!dense.empty())
        {
            dense.drop();
            return 1;
        }
        int64_t freed = 0;
        if (!work.empty())
        {
            auto* obj = work.pop().object;
            if (!live.is_marked(obj))
            {
                get_s_big_object_arenas().erase(obj);
                freed = free_big_object(obj);
            }
        }
        else
        {
            while (pool < kSizeClassPoolCount && !arenas[pool])
                ++pool;
            if (pool == kSizeClassPoolCount)
                return 0;
            freed = s_size_class_pools[pool]->sweep_arena(live, --arenas[pool]);
        }
        s_used_bytes -= freed;
        s_heap_bytes -= freed;
        GcPressure::set_used_size(s_used_bytes);
        return 256;
    }
};

static std::unique_ptr<Cycle> cycle;
static bool starting;
static uint64_t fallbacks, last_peak;

static void end_cycle()
{
    last_peak = cycle->budget.peak;
    cycle.reset();
}
} // namespace

uint64_t MarkSweepHeap::incremental_fallbacks()
{
    return fallbacks;
}

void MarkSweepHeap::phase_times(uint64_t& remark, uint64_t& weak)
{
    remark = remark_ns;
    weak = weak_ns;
}

uint64_t MarkSweepHeap::incremental_peak()
{
    return cycle ? cycle->budget.peak : last_peak;
}

bool MarkSweepHeap::incremental_active()
{
    return bool(cycle);
}

bool MarkSweepHeap::begin_incremental(size_t limit)
{
    if (starting || cycle || s_gc_mode == GCMode::DISABLED || !vm::Execution::owned)
        return false;
    starting = true;
    GcFinalizer::run_pending_finalizers();
    starting = false;
    if (s_gc_mode == GCMode::DISABLED)
        return false;
    cycle.reset(new (std::nothrow) Cycle(limit ? limit : 16 * 1024 * 1024));
    if (!cycle)
        return false;
    GcPressure::on_collect();
    remark_ns = weak_ns = 0;
    cycle->roots();
    return true;
}

int MarkSweepHeap::step_incremental(uint64_t ns, uint32_t units)
{
    if (!vm::Execution::owned || starting)
        return -1;
    if (!cycle)
        return 0;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    uint64_t done = 0, check = 0;
    if (!ns && !units)
        units = 1024;
    auto& c = *cycle;
    do
    {
        if (c.budget.failed || (!c.sweeping && c.remarks >= 8) || (!done && GcPressure::should_restart_incremental()))
        {
            collect();
            return 3;
        }
        if (c.sweeping)
        {
            unsigned cost = c.sweep();
            if (!cost)
            {
                ++s_collection_count;
                end_cycle();
                return 0;
            }
            done += cost;
        }
        else if (!c.work.empty())
        {
            done += c.scan();
        }
        else
        {
            c.remark();
            if (c.budget.failed)
                continue;
            return c.sweeping ? 2 : 1;
        }
        if (ns && done >= check)
        {
            if (uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count()) >= ns)
                break;
            check = done + 32;
        }
    } while (!units || done < units);
    return c.sweeping ? 2 : 1;
}
