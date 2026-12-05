#pragma once

#if LEANCLR_GC_MARK_SWEEP

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "alloc/general_allocation.h"
#include "build_config.h"
#include "core/rt_base.h"
#include "gc/gc_common.h"
#include "gc/gc_config.h"
#include "gc/gc_debug.h"
#include "gc/gc_roots.h"
#include "utils/rt_vector.h"
#include "utils/mem_op.h"
#include "vm/rt_managed_types.h"

namespace leanclr
{
namespace gc
{

struct FreeBlockHeader
{
    FreeBlockHeader* next_free;
};

class SmallHeapArena
{
  private:
    static constexpr size_t kMaxBlockCount = 2048;
    static constexpr size_t kBitsPerUseWord = sizeof(size_t) * 8;
    static constexpr size_t kMaxUseChunkCount = kMaxBlockCount / kBitsPerUseWord;
    static_assert(kMaxBlockCount % kBitsPerUseWord == 0, "kMaxBlockCount must be divisible by kBitsPerUseWord");
    static_assert(kMaxUseChunkCount <= 64, "kMaxUseChunkCount must fit in uint64_t chunk mask");

    void* _data;

    uint16_t _block_size;
    uint16_t _block_count;
    uint64_t _available;

    size_t free_bits(size_t word) const
    {
        const auto left = _block_count - word * kBitsPerUseWord;
        return ~_use_bits[word] & (left >= kBitsPerUseWord ? SIZE_MAX : ((size_t(1) << left) - 1));
    }

    size_t _use_bits[kMaxUseChunkCount];
    uint64_t _chunk_in_use_mask;

    bool is_block_in_use(size_t index) const;
    bool is_block_free(size_t index) const;

    void set_block_in_use(size_t index)
    {
        const size_t word_index = index / kBitsPerUseWord;
        assert(word_index < kMaxUseChunkCount);
        _use_bits[word_index] |= size_t(1) << (index % kBitsPerUseWord);
        _chunk_in_use_mask |= uint64_t(1) << word_index;
    }

    void clear_block_in_use(size_t index);
    void* block_at(size_t index) const;
    size_t slot_index(void* block_ptr) const;

    void release_data();
#if LEANCLR_GC_DEBUG
    static bool is_zeroed(void* block, size_t size);
#endif

  public:
    SmallHeapArena(void* arena_data, size_t arena_size, size_t block_size);
    ~SmallHeapArena();

    void* allocate_block(unsigned lane = 0)
    {
        if (!_available)
            return nullptr;
        // Spread writers across the arena. Wrap to any free slot under pressure.
        size_t start = (lane & 3u) * _block_count / 4;
        size_t word = start / kBitsPerUseWord;
        size_t bits = free_bits(word) & (SIZE_MAX << (start % kBitsPerUseWord));
        if (!bits)
        {
            uint64_t later = _available & ((UINT64_MAX << word) & ~(uint64_t(1) << word));
            word = utils::MemOp::count_trailing_zeros_nonzero64(later ? later : _available);
            bits = free_bits(word);
        }
        size_t index = word * kBitsPerUseWord + utils::MemOp::count_trailing_zeros_nonzero(bits);
        void* block = reinterpret_cast<uint8_t*>(_data) + index * _block_size;
#if LEANCLR_GC_DEBUG
        LEANCLR_GC_ASSERT(is_zeroed(block, _block_size), "block is not zeroed");
#endif
        set_block_in_use(index);
        if (!free_bits(word))
            _available &= ~(uint64_t(1) << word);
        return block;
    }

    bool is_full();
    bool is_empty() const;
    size_t get_block_size() const;
    size_t sweep(const GCAliveObjectBitmap& alive_object_bitmap);

  public:
#if LEANCLR_GC_MARK_SWEEP
    bool contains_allocated_block(const void* ptr) const;
    vm::RtObject* find_object_containing(const void* ptr) const;

    void* data() const
    {
        return _data;
    }
#endif
};

class SizeClassPool
{
  private:
    size_t _arena_size;
    size_t _block_size;
    size_t _block_alignment;
    SmallHeapArena* _current_arena;
    utils::Vector<SmallHeapArena*> _arenas;
    size_t _next_find_not_full_start;

    SmallHeapArena* allocate_arena();
    void free_arena(SmallHeapArena* arena);
    SmallHeapArena* find_next_not_full_arena();
    void* allocate_block_slow(unsigned lane);

  public:
    SizeClassPool(size_t arena_size, size_t block_size, size_t block_alignment);

    void* allocate_block(unsigned lane = 0)
    {
        if (LEANCLR_LIKELY(_current_arena != nullptr))
        {
            void* block = _current_arena->allocate_block(lane);
            if (LEANCLR_LIKELY(block != nullptr))
                return block;
        }
        return allocate_block_slow(lane);
    }

    void sweep(const GCAliveObjectBitmap& alive_object_bitmap, int64_t& freed_bytes);

    size_t arena_count() const
    {
        return _arenas.size();
    }

    int64_t sweep_arena(const GCAliveObjectBitmap& live, size_t index);

    size_t block_size() const
    {
        return _block_size;
    }

  public:
#if LEANCLR_GC_MARK_SWEEP
    bool contains_allocated_block(const void* ptr) const;
#endif
};

} // namespace gc
} // namespace leanclr

#endif // LEANCLR_GC_MARK_SWEEP
