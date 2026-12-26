#include "diagnostics/recorder.h"
#include "public/diagnostics.h"
#include <cstring>
#include <new>

// Keep the size of the recorder from shifting the MSVC switch dispatcher
// and changing hot handler alignment across diagnostic configurations.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma code_seg(push, ".text$zdiag")
#endif

static_assert(sizeof(LeanclrDiagRecord) == 72 && sizeof(LeanclrDiagHeader) == 40, "Unexpected diagnostics wire layout");

extern "C" uint32_t leanclr_diag_get_capabilities(void)
{
    return LEANCLR_DIAGNOSTICS + LEANCLR_DIAG_METHODS;
}

#if !LEANCLR_DIAGNOSTICS
extern "C" int32_t leanclr_diag_start(const LeanclrDiagConfig* config, uint32_t* session)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_get_counters(uint32_t session, LeanclrDiagCounters* counters)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_get_stack(uint32_t session, LeanclrDiagFrame* out, uint32_t capacity, uint32_t* needed)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_begin_frame(uint32_t session, uint64_t frame)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_end_frame(uint32_t session, uint64_t frame)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_register_marker(uint32_t session, const char* name, uint32_t* marker)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_begin(uint32_t session, uint32_t marker)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_end(uint32_t session, uint32_t marker)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_stop(uint32_t session)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_read(uint32_t session, LeanclrDiagPage* page)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}

extern "C" int32_t leanclr_diag_release(uint32_t session)
{
    return LEANCLR_DIAG_UNSUPPORTED;
}
#else
#include "alloc/general_allocation.h"
#include "gc/garbage_collector.h"
#include "gc/gc_pressure.h"
#include <atomic>
#include "vm/execution.h"
#include "host/services.h"
#include "metadata/module_def.h"

namespace leanclr
{
namespace diagnostics
{
#if defined(LEANCLR_STATIC)
thread_local uint32_t active;
#else
static thread_local uint32_t active_id;

uint32_t active_id_v1() noexcept
{
    return active_id;
}
#endif

namespace
{
using namespace metadata;
using Record = LeanclrDiagRecord;
using Heap = gc::GarbageCollector;

struct Node
{
    const RtMethodInfo* method;
    const Body* body;
    uint32_t parent, backend, site;
    uint64_t calls, errors, partial, elapsed, self, allocated, own_bytes, handoffs, resumed_ns;
};

struct Frame
{
    uint64_t start, bytes, children, child_bytes;
    uint32_t id, invocation, backend, site;
    uint64_t resumed_at;
};

struct Marker
{
    char name[56];
};

struct Session
{
    LeanclrDiagConfig config;
    LeanclrDiagCounters stats;
    uint32_t id, seq, head, pending, marker_count, nesting, mask, invocation;
    uint32_t drain_node, symbol_offset, footer;
    uint64_t start, last, allocated, collections, frame;
    bool in_frame;
    Record* records;
    Frame* stack;
    Node* nodes;
    uint32_t* table;
    Marker* markers;
    uint32_t* regions;
};

thread_local Session* current;
thread_local bool busy;
// One session across the runtime. Only start/release contend, never probes.
std::atomic_flag claimed = ATOMIC_FLAG_INIT;
uint32_t epoch;

void set_active(uint32_t id)
{
#if defined(LEANCLR_STATIC)
    active = id;
#else
    active_id = id;
#endif
}

struct Guard
{
    Guard()
    {
        busy = true;
    }

    ~Guard()
    {
        busy = false;
    }
};

uint64_t now(Session& s)
{
    int64_t t = host::Services::monotonic_nanoseconds();
    // The epoch may be negative. Bias into unsigned order before subtracting.
    uint64_t stamp = static_cast<uint64_t>(t) ^ (uint64_t(1) << 63);
    if (stamp < s.last)
    {
        ++s.stats.clock_errors;
        return s.last;
    }
    return s.last = stamp;
}

uint64_t allocated()
{
#if defined(LEANCLR_EXECUTION_FULL)
    return static_cast<uint64_t>(gc::GcPressure::get_diagnostic_thread_bytes());
#else
    return static_cast<uint64_t>(gc::GcPressure::get_total_allocated_bytes());
#endif
}

void snapshot(Session& s, uint64_t time)
{
#if defined(LEANCLR_EXECUTION_FULL)
    vm::ManagedExecutionScope ownership;
#endif
    s.stats.elapsed_ns = time - s.start;
    s.stats.allocated_bytes = allocated() - s.allocated;
    s.stats.collections = static_cast<uint64_t>(Heap::get_collection_count()) - s.collections;
    s.stats.heap_used = static_cast<uint64_t>(Heap::get_used_size());
    s.stats.heap_size = static_cast<uint64_t>(Heap::get_heap_size());
}

void event(Session& s, uint16_t kind, uint32_t id, uint64_t value, uint64_t time, uint16_t flags = 0)
{
    if (s.pending == s.config.max_records)
    {
        ++s.stats.dropped;
        return;
    }
    auto& r = s.records[(s.head + s.pending) % s.config.max_records];
    r = {};
    r.kind = kind;
    r.flags = flags;
    r.id = id;
    r.values[0] = time - s.start;
    r.values[1] = value;
    r.values[2] = allocated() - s.allocated;
    if (++s.pending > s.stats.peak_records)
        s.stats.peak_records = s.pending;
}

uint32_t node(Session& s, const RtMethodInfo* method, const Body* body, uint32_t backend, uint32_t parent, uint32_t site)
{
    uintptr_t key = reinterpret_cast<uintptr_t>(method) ^ reinterpret_cast<uintptr_t>(body);
    uint32_t pos = (static_cast<uint32_t>(key >> 3) * 0x9e3779b1u) ^ (parent * 0x85ebca6bu) ^ (site * 0xc2b2ae35u) ^ backend;
    pos ^= pos >> 16;
    // Bound probe time even under degenerate collisions. IDs start at 1.
    for (uint32_t i = 0; i < 32; ++i, ++pos)
    {
        auto& id = s.table[pos & s.mask];
        if (!id)
        {
            if (s.stats.nodes == s.config.max_nodes)
                break;
            id = ++s.stats.nodes;
            Node& n = s.nodes[id - 1];
            n.method = method;
            n.body = body;
            n.backend = backend;
            n.parent = parent;
            n.site = site;
            return id;
        }
        auto& n = s.nodes[id - 1];
        if (n.parent == parent && n.method == method && n.body == body && n.site == site && n.backend == backend)
            return id;
    }
    return 0;
}

uint32_t token(const Node& n)
{
    return n.method ? n.method->token : n.body->token;
}

void pop(Session& s, uint32_t outcome, uint64_t end)
{
    auto depth = --s.stats.depth;
    if (outcome == LEANCLR_DIAG_PARTIAL)
        ++s.stats.partial;
    else if (outcome == LEANCLR_DIAG_ERROR)
        ++s.stats.errors;
    else
        ++s.stats.completed;
    if (depth >= s.config.max_depth)
        return;
    Frame& f = s.stack[depth];
    if (s.config.mode == LEANCLR_DIAG_INSTRUMENT)
    {
        uint64_t elapsed = end - f.start, bytes = allocated() - f.bytes;
        if (depth)
        {
            s.stack[depth - 1].children += elapsed;
            s.stack[depth - 1].child_bytes += bytes;
        }
        if (f.id)
        {
            Node& n = s.nodes[f.id - 1];
            n.elapsed += elapsed;
            n.self += elapsed - f.children;
            n.allocated += bytes;
            n.own_bytes += bytes - f.child_bytes;
            if (f.backend == LEANCLR_DIAG_INTERP && n.backend == LEANCLR_DIAG_AOT)
                n.resumed_ns += end - f.resumed_at;
        }
    }
    if (f.id)
    {
        Node& n = s.nodes[f.id - 1];
        n.errors += outcome == LEANCLR_DIAG_ERROR;
        n.partial += outcome == LEANCLR_DIAG_PARTIAL;
    }
    if (s.config.flags & LEANCLR_DIAG_EVENTS)
        event(s, LEANCLR_DIAG_EXIT, f.id, f.invocation, end, static_cast<uint16_t>(outcome));
}

uint64_t tick(Session& s)
{
    return (s.config.mode == LEANCLR_DIAG_INSTRUMENT || s.config.flags & LEANCLR_DIAG_EVENTS) ? now(s) : s.last;
}

bool valid(uint32_t id)
{
    return !busy && current && current->id == id;
}

bool recording(uint32_t id)
{
    return valid(id) && current->stats.recording;
}

bool owns(uint64_t ticket)
{
    return active && !busy && (ticket >> 32) == active && static_cast<uint32_t>(ticket) == current->stats.depth && current->stats.depth != 0;
}
} // namespace

uint64_t enter_v1(const metadata::RtMethodInfo* method, const Body* body, uint32_t backend) noexcept
{
    if (!active || busy)
        return 0;
    Guard guard;
    auto& s = *current;
    const uint32_t depth = s.stats.depth++;
    if (s.stats.depth > s.stats.peak_depth)
        s.stats.peak_depth = s.stats.depth;
    ++s.stats.calls;
    if (depth >= s.config.max_depth)
        ++s.stats.truncated;
    else
    {
        const uint32_t parent = depth ? s.stack[depth - 1].id : 0;
        const uint32_t site = depth ? s.stack[depth - 1].site : UINT32_MAX;
        uint32_t id = (depth && !parent) ? 0 : node(s, method, body, backend, parent, site);
        if (id)
            ++s.nodes[id - 1].calls;
        else
            ++s.stats.unknown;
        Frame& f = s.stack[depth];
        f = {tick(s), s.config.mode == LEANCLR_DIAG_INSTRUMENT ? allocated() : 0, 0, 0, id, ++s.invocation, backend, UINT32_MAX};
        if (s.config.flags & LEANCLR_DIAG_EVENTS)
            event(s, LEANCLR_DIAG_ENTER, id, f.invocation, f.start);
    }
    return (uint64_t(active) << 32) | s.stats.depth;
}

void leave_v1(uint64_t ticket, uint32_t outcome) noexcept
{
    if (!owns(ticket))
        return;
    Guard guard;
    pop(*current, outcome, tick(*current));
}

void site_v1(uint64_t ticket, uint32_t offset) noexcept
{
    if (owns(ticket) && current->stats.depth <= current->config.max_depth)
        current->stack[current->stats.depth - 1].site = offset;
}

void interp_site(uint32_t offset) noexcept
{
    if (!busy && current->stats.depth && current->stats.depth <= current->config.max_depth)
        current->stack[current->stats.depth - 1].site = offset;
}

bool handoff(uint64_t ticket, uint32_t il) noexcept
{
    if (!owns(ticket))
        return false;
    Guard guard;
    auto& s = *current;
    ++s.stats.handoffs;
    if (s.stats.depth <= s.config.max_depth)
    {
        auto& f = s.stack[s.stats.depth - 1];
        f.backend = LEANCLR_DIAG_INTERP;
        f.site = UINT32_MAX;
        f.resumed_at = now(s);
        if (f.id)
            ++s.nodes[f.id - 1].handoffs;
        event(s, LEANCLR_DIAG_HANDOFF, f.id, il, f.resumed_at);
    }
    return true;
}

void shutdown() noexcept
{
    if (current && current->stats.recording)
        leanclr_diag_stop(current->id);
}

namespace
{
// Produce symbols only as the owner drains a stopped session. Neither resolution
// nor managed allocation is required. Module metadata lives until process exit.
struct Name
{
    char text[512]{};
    uint32_t length = 0;
    bool truncated = false;

    void add(const char* part)
    {
        if (!part)
            part = "?";
        while (*part && length + 1 < sizeof(text))
            text[length++] = *part++;
        if (*part)
            truncated = true;
    }

    void definition(uint32_t gid)
    {
        auto* mod = RtModuleDef::get_module_by_id(RtMetadata::decode_module_id_from_gid(gid));
        if (mod)
        {
            auto row = mod->get_cli_image().read_type_def(RtMetadata::decode_rid_from_gid(gid));
            if (row)
            {
                auto name = mod->get_string(row->type_name);
                auto ns = mod->get_string(row->type_namespace);
                if (ns.is_ok() && *ns.unwrap())
                {
                    add(ns.unwrap());
                    add(".");
                }
                if (name.is_ok())
                {
                    add(name.unwrap());
                    return;
                }
            }
        }
        add("?");
    }

    void type(const RtTypeSig* t, unsigned depth)
    {
        if (!t || depth > 12 || truncated)
        {
            add("?");
            return;
        }
        using E = RtElementType;
        static constexpr const char* primitives[] = {"?",     "Void",   "Boolean", "Char",   "SByte",  "Byte",   "Int16", "UInt16",
                                                     "Int32", "UInt32", "Int64",   "UInt64", "Single", "Double", "String"};
        unsigned e = static_cast<unsigned>(t->ele_type);
        if (e < sizeof(primitives) / sizeof(*primitives))
            add(primitives[e]);
        else
            switch (t->ele_type)
            {
            case E::Class:
            case E::ValueType:
                definition(t->data.type_def_gid);
                break;
            case E::GenericInst:
                definition(t->data.generic_class->base_type_def_gid);
                args(t->data.generic_class->class_inst, depth + 1);
                break;
            case E::Array:
            {
                auto* array = t->data.array_type;
                type(array->ele_type, depth + 1);
                add(array->rank == 1 ? "[*" : "[");
                for (unsigned i = 1; i < array->rank && !truncated; ++i)
                    add(",");
                add("]");
                break;
            }
            case E::SZArray:
            case E::Ptr:
                type(t->data.element_type, depth + 1);
                add(t->ele_type == E::Ptr ? "*" : "[]");
                break;
            case E::Object:
                add("Object");
                break;
            case E::I:
                add("IntPtr");
                break;
            case E::U:
                add("UIntPtr");
                break;
            default:
                add("?");
                break;
            }
        if (t->by_ref)
            add("&");
    }

    void args(const RtGenericInst* inst, unsigned depth = 0)
    {
        if (!inst)
            return;
        add("<");
        for (uint32_t i = 0; i < inst->generic_arg_count && !truncated; i++)
        {
            if (i)
                add(",");
            type(inst->generic_args[i], depth);
        }
        add(">");
    }

    explicit Name(const Node& n)
    {
        if (!n.method)
        {
            add(n.body->name);
            return;
        }
        auto* m = n.method;
        auto* k = m->parent;
        if (k->image)
        {
            add(k->image->get_name_no_ext());
            add("!");
        }
        if (k->namespaze && *k->namespaze)
        {
            add(k->namespaze);
            add(".");
        }
        add(k->name);
        if (m->generic_method)
            args(m->generic_method->generic_context.class_inst);
        add("::");
        add(m->name);
        if (m->generic_method)
            args(m->generic_method->generic_context.method_inst);
    }
};

bool next(Session& s, Record& r)
{
    if (s.pending)
    {
        r = s.records[s.head];
        s.head = (s.head + 1) % s.config.max_records;
        --s.pending;
        return true;
    }
    if (s.stats.recording)
        return false;
    if (s.drain_node < s.stats.nodes)
    {
        auto& n = s.nodes[s.drain_node];
        uint32_t id = s.drain_node + 1;
        if (s.symbol_offset == UINT32_MAX - 1)
        {
            r.kind = LEANCLR_DIAG_IDENTITY;
            r.id = id;
            r.values[2] = n.handoffs;
            r.values[3] = n.resumed_ns;
            if (n.body)
            {
                r.parent = n.body->body_id;
                r.detail = n.body->level;
                std::memcpy(r.values, n.body->mvid, 16);
            }
            else if (n.method && n.method->parent->image)
            {
                auto& image = n.method->parent->image->get_cli_image();
                auto row = image.read_module(1);
                auto& heap = image.get_guid_heap();
                if (row && row->mvid && row->mvid <= heap.size / 16 && heap.data)
                    std::memcpy(r.values, heap.data + (row->mvid - 1) * 16, 16);
            }
            s.symbol_offset = UINT32_MAX;
            return true;
        }
        if (s.symbol_offset != UINT32_MAX)
        {
            Name name(n);
            uint32_t left = name.length - s.symbol_offset;
            uint32_t len = left < 55 ? left : 55;
            r.kind = LEANCLR_DIAG_SYMBOL;
            r.id = id;
            r.parent = token(n);
            r.detail = s.symbol_offset;
            std::memcpy(r.values, name.text + s.symbol_offset, len);
            s.symbol_offset += len;
            if (len == left)
            {
                s.symbol_offset = UINT32_MAX - 1;
                r.flags = name.truncated ? 3 : 1;
            }
            return true;
        }
        r = {LEANCLR_DIAG_NODE,
             static_cast<uint16_t>(n.backend),
             id,
             n.parent,
             n.site,
             {n.calls, n.errors, n.partial, n.elapsed, n.self, n.allocated, n.own_bytes}};
        s.symbol_offset = 0;
        ++s.drain_node;
        return true;
    }
    auto& a = s.stats;
    if (s.footer == 0)
    {
        r = {LEANCLR_DIAG_TOTALS, 0,
             a.session_bytes,     a.peak_depth,
             a.peak_records,      {a.elapsed_ns, a.allocated_bytes, a.collections, a.calls, a.completed, a.errors, a.partial}};
        ++s.footer;
        return true;
    }
    if (s.footer == 1)
    {
        r = {LEANCLR_DIAG_LOSS, 0, a.nodes, 0, s.config.flags, {a.handoffs, a.dropped, a.truncated, a.unknown, a.clock_errors, a.heap_used, a.heap_size}};
        ++s.footer;
        return true;
    }
    return false;
}

int32_t frame_boundary(uint32_t id, uint64_t frame, bool begin)
{
    if (!recording(id))
        return LEANCLR_DIAG_INVALID;
    auto& s = *current;
    if (s.in_frame == begin || (!begin && frame != s.frame))
        return LEANCLR_DIAG_INVALID;
    Guard guard;
    s.frame = frame;
    s.in_frame = begin;
    event(s, begin ? LEANCLR_DIAG_FRAME_BEGIN : LEANCLR_DIAG_FRAME_END, 0, frame, now(s));
    return LEANCLR_DIAG_OK;
}

int32_t marker_boundary(uint32_t id, uint32_t marker, bool begin)
{
    if (!recording(id) || !marker || marker > current->marker_count)
        return LEANCLR_DIAG_INVALID;
    auto& s = *current;
    if (begin)
    {
        if (s.nesting >= s.config.max_depth)
            return LEANCLR_DIAG_LIMIT;
        s.regions[s.nesting++] = marker;
    }
    else
    {
        if (!s.nesting || s.regions[s.nesting - 1] != marker)
            return LEANCLR_DIAG_INVALID;
        --s.nesting;
    }
    Guard guard;
    event(s, begin ? LEANCLR_DIAG_MARKER_BEGIN : LEANCLR_DIAG_MARKER_END, marker, 0, now(s));
    return LEANCLR_DIAG_OK;
}
} // namespace
} // namespace diagnostics
} // namespace leanclr

using namespace leanclr;
using namespace leanclr::diagnostics;
extern "C"
{
    int32_t leanclr_diag_start(const LeanclrDiagConfig* config, uint32_t* session)
    {
        if (current || busy)
            return LEANCLR_DIAG_BUSY;
        if (!config || !session || config->size < sizeof(*config) || config->version != LEANCLR_DIAG_VERSION || config->mode < 1 || config->mode > 3 ||
            (config->flags & ~uint32_t(LEANCLR_DIAG_EVENTS)) || (config->mode == LEANCLR_DIAG_COUNTERS && config->flags))
            return LEANCLR_DIAG_INVALID;
        if (config->mode > leanclr_diag_get_capabilities())
            return LEANCLR_DIAG_UNSUPPORTED;
        Guard guard;
        auto c = *config;
        if (!c.max_depth)
            c.max_depth = 256;
        if (!c.max_records)
            c.max_records = 256;
        if (!c.max_markers)
            c.max_markers = 32;
        if (!c.max_nodes)
            c.max_nodes = c.mode == LEANCLR_DIAG_INSTRUMENT ? 4096 : 512;
        if (c.max_depth > 65536 || c.max_records > 1048576 || c.max_nodes > 262144 || c.max_markers > 65536)
            return LEANCLR_DIAG_LIMIT;
        if (c.mode == LEANCLR_DIAG_COUNTERS)
            c.max_nodes = 0;
        uint32_t slots = 1;
        while (slots < 2 * c.max_nodes)
            slots *= 2;
        // Only one allocation. Bounds above keep the sum below 128 MiB on 32-bit targets.
        size_t bytes = sizeof(Session) + sizeof(Record) * c.max_records + sizeof(Frame) * (c.max_nodes ? c.max_depth : 0) + sizeof(Node) * c.max_nodes +
                       sizeof(Marker) * c.max_markers + sizeof(uint32_t) * (slots + c.max_depth);
        if (claimed.test_and_set(std::memory_order_acquire))
            return LEANCLR_DIAG_BUSY;
        if (epoch == UINT32_MAX)
        {
            claimed.clear(std::memory_order_release);
            return LEANCLR_DIAG_LIMIT;
        }
        auto* storage = alloc::GeneralAllocation::malloc_zeroed(bytes);
        if (!storage)
        {
            claimed.clear(std::memory_order_release);
            return LEANCLR_DIAG_OOM;
        }
        auto& s = *new (storage) Session{};
        s.id = ++epoch;
        s.config = c;
        s.mask = slots - 1;
        s.records = reinterpret_cast<Record*>(&s + 1);
        s.stack = reinterpret_cast<Frame*>(s.records + c.max_records);
        s.nodes = reinterpret_cast<Node*>(s.stack + (c.max_nodes ? c.max_depth : 0));
        s.markers = reinterpret_cast<Marker*>(s.nodes + c.max_nodes);
        s.table = reinterpret_cast<uint32_t*>(s.markers + c.max_markers);
        s.regions = s.table + slots;
        s.stats.session_bytes = static_cast<uint32_t>(bytes);
        s.stats.recording = 1;
        s.allocated = allocated();
#if defined(LEANCLR_EXECUTION_FULL)
        vm::ManagedExecutionScope ownership;
#endif
        s.collections = static_cast<uint64_t>(Heap::get_collection_count());
        s.start = now(s);
        event(s, LEANCLR_DIAG_START, 0, LEANCLR_DIAGNOSTICS, s.start);
        current = &s;
        *session = s.id;
        if (c.max_nodes)
            set_active(s.id);
        return LEANCLR_DIAG_OK;
    }

    int32_t leanclr_diag_get_counters(uint32_t id, LeanclrDiagCounters* counters)
    {
        if (!valid(id) || !counters)
            return LEANCLR_DIAG_INVALID;
        Guard guard;
        if (current->stats.recording)
            snapshot(*current, now(*current));
        *counters = current->stats;
        return LEANCLR_DIAG_OK;
    }

    int32_t leanclr_diag_get_stack(uint32_t id, LeanclrDiagFrame* out, uint32_t capacity, uint32_t* needed)
    {
        if (!recording(id) || !needed || (!out && capacity))
            return LEANCLR_DIAG_INVALID;
        auto& s = *current;
        if (!s.config.max_nodes)
            return LEANCLR_DIAG_UNSUPPORTED;
        *needed = s.stats.depth;
        uint32_t count = s.stats.depth < s.config.max_depth ? s.stats.depth : s.config.max_depth;
        if (capacity < count)
            return LEANCLR_DIAG_LIMIT;
        for (uint32_t i = 0; i < count; i++)
        {
            auto& f = s.stack[i];
            out[i] = {f.id, f.backend, f.id ? token(s.nodes[f.id - 1]) : 0, f.invocation};
        }
        return count == s.stats.depth ? LEANCLR_DIAG_OK : LEANCLR_DIAG_LIMIT;
    }

    int32_t leanclr_diag_begin_frame(uint32_t id, uint64_t frame)
    {
        return frame_boundary(id, frame, true);
    }

    int32_t leanclr_diag_end_frame(uint32_t id, uint64_t frame)
    {
        return frame_boundary(id, frame, false);
    }

    int32_t leanclr_diag_begin(uint32_t id, uint32_t marker)
    {
        return marker_boundary(id, marker, true);
    }

    int32_t leanclr_diag_end(uint32_t id, uint32_t marker)
    {
        return marker_boundary(id, marker, false);
    }

    int32_t leanclr_diag_register_marker(uint32_t id, const char* name, uint32_t* marker)
    {
        if (!recording(id) || !name || !*name || !marker)
            return LEANCLR_DIAG_INVALID;
        auto& s = *current;
        for (uint32_t i = 0; i < s.marker_count; i++)
            if (!std::strcmp(s.markers[i].name, name))
            {
                *marker = i + 1;
                return LEANCLR_DIAG_OK;
            }
        if (s.marker_count == s.config.max_markers || s.pending == s.config.max_records || std::strlen(name) >= sizeof(Marker))
            return LEANCLR_DIAG_LIMIT;
        auto& r = s.records[(s.head + s.pending) % s.config.max_records];
        std::strcpy(s.markers[s.marker_count].name, name);
        *marker = ++s.marker_count;
        event(s, LEANCLR_DIAG_MARKER_NAME, *marker, 0, s.last);
        std::memcpy(r.values, &s.markers[*marker - 1], sizeof(Marker));
        return LEANCLR_DIAG_OK;
    }

    int32_t leanclr_diag_stop(uint32_t id)
    {
        if (!recording(id))
            return LEANCLR_DIAG_INVALID;
        Guard guard;
        set_active(0);
        auto& s = *current;
        uint64_t t = now(s);
        while (s.stats.depth)
            pop(s, LEANCLR_DIAG_PARTIAL, t);
        while (s.nesting)
            event(s, LEANCLR_DIAG_MARKER_END, s.regions[--s.nesting], 0, t, LEANCLR_DIAG_PARTIAL);
        if (s.in_frame)
            event(s, LEANCLR_DIAG_FRAME_END, 0, s.frame, t, LEANCLR_DIAG_PARTIAL);
        event(s, LEANCLR_DIAG_STOP, 0, 0, t);
        snapshot(s, t);
        s.stats.recording = 0;
        return LEANCLR_DIAG_OK;
    }

    int32_t leanclr_diag_read(uint32_t id, LeanclrDiagPage* page)
    {
        if (!valid(id) || !page)
            return LEANCLR_DIAG_INVALID;
        Guard guard;
        auto& s = *current;
        auto& h = page->header;
        h = {0x3144434c, 1, id, s.seq, 0, sizeof(Record), 0, s.config.mode, s.stats.dropped};
#if defined(LEANCLR_EXECUTION_FULL)
        vm::ManagedExecutionScope ownership;
#endif
        while (h.count < 32)
        {
            auto& r = page->records[h.count];
            r = {};
            if (!next(s, r))
                break;
            ++h.count;
        }
        if (!h.count)
            return LEANCLR_DIAG_EMPTY;
        const auto* data = reinterpret_cast<const uint8_t*>(page->records);
        for (size_t i = 0; i < h.count * sizeof(Record); ++i)
            h.checksum = h.checksum * 31u + data[i];
        ++s.seq;
        return LEANCLR_DIAG_OK;
    }

    int32_t leanclr_diag_release(uint32_t id)
    {
        if (!valid(id))
            return LEANCLR_DIAG_INVALID;
        if (current->stats.recording)
            return LEANCLR_DIAG_BUSY;
        Guard guard;
        alloc::GeneralAllocation::free(current);
        current = nullptr;
        claimed.clear(std::memory_order_release);
        return LEANCLR_DIAG_OK;
    }
}
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#pragma code_seg(pop)
#endif
