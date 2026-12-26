#include "interp/basic_block_splitter.h"
#include "interp/instruction_passes.h"
#include <new>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
using namespace leanclr;

static void check(bool condition)
{
    if (!condition)
        std::abort();
}

static void split(const uint8_t* bytes, size_t count, bool valid)
{
    metadata::RtMethodBody body = {};
    body.code = bytes;
    body.code_size = static_cast<uint32_t>(count);
    alloc::MemPool pool;
    interp::BasicBlockSplitter splitter(&body, &pool);
    auto result = splitter.split();
    if (valid)
        check(result.is_ok());
    else
        check(result.is_err() && result.unwrap_err() == RtErr::BadImageFormat);
}

template <class Op>
static interp::EncodedInstruction* encode(alloc::MemPool& pool, Op op)
{
    auto* storage = pool.malloc_zeroed(sizeof(interp::EncodedInstruction) + sizeof(Op), alignof(interp::EncodedInstruction));
    auto* inst = new (storage) interp::EncodedInstruction{sizeof(Op), 0, 0};
    new (inst->data()) Op(op);
    return inst;
}

static void test_copy_pass()
{
    using namespace interp;
    using Code = ll::OpCodeEnum;
    alloc::MemPool pool;
    BasicBlock block(&pool);
    auto* store = encode(pool, ll::StLocI4{static_cast<uint16_t>(Code::StLocI4), 65000, 1});
    auto* reload = encode(pool, ll::LdLocI4{static_cast<uint16_t>(Code::LdLocI4), 1, 65000});
    auto* store8 = encode(pool, ll::StLocI8{static_cast<uint16_t>(Code::StLocI8), 9, 2});
    auto* reload8 = encode(pool, ll::LdLocI8{static_cast<uint16_t>(Code::LdLocI8), 2, 9});
    auto* cost = encode(pool, ll::ProfileAddCost{static_cast<uint16_t>(Code::ProfileAddCost)});
    InstructionPasses::run(block, InstructionPasses::RemoveRedundantCopies);
    for (auto* inst : {store, reload, store8, reload8, cost})
        block.insts.push_back(inst);
    InstructionPasses::run(block, 0);
    check(block.insts.size() == 5);
    InstructionPasses::run(block, InstructionPasses::RemoveRedundantCopies);
    check(block.insts.size() == 3 && block.insts[0] == store && block.insts[1] == store8 && block.insts[2] == cost);

    auto* other_src = encode(pool, ll::LdLocI4{static_cast<uint16_t>(Code::LdLocI4), 2, 65000});
    auto* other_dst = encode(pool, ll::LdLocI4{static_cast<uint16_t>(Code::LdLocI4), 1, 65001});
    auto* narrow = encode(pool, ll::LdLocI1{static_cast<uint16_t>(Code::LdLocI1), 1, 65000});
    auto* wide = encode(pool, ll::LdLocI8{static_cast<uint16_t>(Code::LdLocI8), 1, 65000});
    BasicBlock boundaries(&pool);
    for (auto* inst : {store, other_src, store, other_dst, store, narrow, store, wide, store, cost, reload, store})
        boundaries.insts.push_back(inst);
    BasicBlock successor(&pool);
    boundaries.next_bb = &successor;
    successor.insts.push_back(reload);
    InstructionPasses::run(boundaries, InstructionPasses::RemoveRedundantCopies);
    InstructionPasses::run(successor, InstructionPasses::RemoveRedundantCopies);
    check(boundaries.insts.size() == 12 && successor.insts.size() == 1);
}

int main()
{
    test_copy_pass();
    const uint8_t good[] = {0x45, 1, 0, 0, 0, 0, 0, 0, 0, 0x2a};
    const interp::il::OpCodeInfo* op = nullptr;
    check(interp::il::OpCodes::try_decode_opcode_info(good, good + sizeof(good), op));
    for (size_t n = 1; n < 9; ++n)
    {
        size_t size = 123;
        check(!interp::il::OpCodes::try_get_opcode_size(good, good + n, op, size) && size == 123);
        split(good, n, false);
    }
    split(good, sizeof(good), true);
    const uint8_t huge[] = {0x45, 0xff, 0xff, 0xff, 0xff};
    split(huge, sizeof(huge), false);
    const uint8_t prefix[] = {0xfe};
    split(prefix, sizeof(prefix), false);
    const uint8_t ldc[] = {0x21, 0, 0};
    split(ldc, sizeof(ldc), false);
    const uint8_t forward[] = {0x38, 0xff, 0xff, 0xff, 0x7f, 0x2a};
    split(forward, sizeof(forward), false);
    const uint8_t backward[] = {0x38, 0, 0, 0, 0x80, 0x2a};
    split(backward, sizeof(backward), false);
    const uint8_t middle[] = {0x2b, 1, 0x20, 0, 0, 0, 0, 0x2a};
    split(middle, sizeof(middle), false);
    const uint8_t loop[] = {0x2b, 0xfe};
    split(loop, sizeof(loop), true);
    const uint8_t bad_switch[] = {0x45, 1, 0, 0, 0, 0xff, 0xff, 0xff, 0x7f, 0x2a};
    split(bad_switch, sizeof(bad_switch), false);
    metadata::RtMethodBody body = {};
    const uint8_t ret[] = {0x2a};
    body.code = ret;
    body.code_size = 1;
    metadata::RtExceptionClause clause = {};
    clause.try_offset = UINT32_MAX;
    clause.try_length = 2;
    body.exception_clauses.push_back(clause);
    alloc::MemPool pool;
    interp::BasicBlockSplitter splitter(&body, &pool);
    auto error = splitter.split();
    check(error.is_err() && error.unwrap_err() == RtErr::BadImageFormat);
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    auto* pages = static_cast<uint8_t*>(VirtualAlloc(nullptr, info.dwPageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    check(pages != nullptr);
    DWORD old;
    check(VirtualProtect(pages + info.dwPageSize, info.dwPageSize, PAGE_NOACCESS, &old) != 0);
    for (size_t n = 1; n < 9; ++n)
    {
        auto* p = pages + info.dwPageSize - n;
        std::memcpy(p, good, n);
        split(p, n, false);
    }
    VirtualFree(pages, 0, MEM_RELEASE);
#endif
    std::puts("IL bounds passed");
}
