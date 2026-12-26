#include "transformer.h"
#include "il_opcodes.h"
#include "profile/profile.h"
#include "vm/method.h"
#include "vm/class.h"
#include "instruction_passes.h"
#include "metadata/module_def.h"
#include "utils/platform.h"
#include "vm/field.h"
#include <climits>
#include <cstring>
#include <new>

namespace leanclr
{
namespace interp
{
using ll::OpCodeEnum;

RtResultVoid Transformer::emit_numeric(InstructionOperands& operands, const NumericOpcodes& opcodes, RtEvalStackDataType type)
{
    switch (type)
    {
    case RtEvalStackDataType::I4:
        operands.opcode = opcodes.i4;
        break;
    case RtEvalStackDataType::I8:
        operands.opcode = opcodes.i8;
        break;
    case RtEvalStackDataType::R4:
        operands.opcode = opcodes.r4;
        break;
    case RtEvalStackDataType::R8:
        operands.opcode = opcodes.r8;
        break;
    case RtEvalStackDataType::RefOrPtr:
        operands.opcode = utils::Platform::select_arch(opcodes.i4, opcodes.i8);
        break;
    default:
        RET_ERR(RtErr::ExecutionEngine);
    }
    return append_instruction(operands);
}

RtResultVoid Transformer::append_instruction(InstructionOperands& operands)
{
    if (operands.opcode == OpCodeEnum::Nop)
        RET_VOID_OK();
    if (operands.opcode == OpCodeEnum::Illegal || operands.opcode >= OpCodeEnum::__Count)
        RET_ERR(RtErr::ExecutionEngine);

    if (operands.field)
    {
        operands.field_offset = vm::Field::get_field_offset_includes_object_header_for_reference_type(operands.field);
        UNWRAP_OR_RET_ERR_ON_FAIL(operands.field_size, vm::Field::get_field_size(operands.field));
    }
    if (!ll::OpCodes::validate_operands(operands.opcode, operands))
        RET_ERR(RtErr::ExecutionEngine);

    size_t byte_size = ll::OpCodes::get_instruction_size(operands.opcode);
    const bool is_switch = operands.opcode == OpCodeEnum::Switch;
    if (is_switch)
    {
        if (operands.switch_targets.count > (INT32_MAX - byte_size) / sizeof(int32_t))
            RET_ERR(RtErr::ExecutionEngine);
        byte_size += operands.switch_targets.count * sizeof(int32_t);
    }
    const size_t allocation_size = utils::MemOp::align_up(sizeof(EncodedInstruction) + byte_size, alignof(EncodedInstruction));
    void* storage = _pool->malloc_zeroed(allocation_size, alignof(EncodedInstruction));
    auto* inst = new (storage) EncodedInstruction{byte_size, _cur_il_offset, 0};
    uint8_t* end = ll::OpCodes::write_instruction_to_data(inst->data(), operands.opcode, operands);
    assert(end == inst->data() + ll::OpCodes::get_instruction_size(operands.opcode));

    const size_t branch_offset = ll::OpCodes::get_branch_patch_offset(operands.opcode);
    if (branch_offset != static_cast<size_t>(-1))
    {
        if (!operands.target)
            RET_ERR(RtErr::ExecutionEngine);
        _branch_patches.push_back({inst, operands.target, branch_offset});
    }
    if (is_switch)
    {
        for (size_t i = 0; i < operands.switch_targets.count; ++i)
        {
            const BasicBlock* target = operands.switch_targets.targets[i];
            if (!target)
                RET_ERR(RtErr::ExecutionEngine);
            _branch_patches.push_back({inst, target, sizeof(ll::Switch) + i * sizeof(int32_t)});
        }
    }
    _cur_bb->insts.push_back(inst);
    RET_VOID_OK();
}

static void classify_kernel(RtInterpMethodInfo* info, const metadata::RtMethodInfo* method, metadata::RtModuleDef* mod,
                            const metadata::RtMethodBody& methodBody)
{
    // A closed loop cannot discover new receivers, take addresses or call out.
    uint8_t mask = 0;
    bool writer = false, graph = false, deferred = false;
    auto eligible = [&]
    {
        auto scalar = [](const metadata::RtTypeSig* t)
        {
            using E = metadata::RtElementType;
            return !t->is_by_ref() && (t->ele_type == E::I4 || t->ele_type == E::I8 || t->ele_type == E::R4 || t->ele_type == E::R8);
        };
#if LEANCLR_PGO_PROFILE
        return false;
#endif
        if (profile::Profile::is_enabled() || !methodBody.exception_clauses.empty() || info->max_stack_object_size > 64 || method->generic_method ||
            method->generic_container || (!scalar(method->return_type) && method->return_type->ele_type != metadata::RtElementType::Void))
            return false;
        const unsigned receiver = vm::Method::is_static(method) ? 0 : 1;
        if (receiver && vm::Class::is_value_type(method->parent))
            return false;
        mask = static_cast<uint8_t>(receiver);
        for (unsigned i = 0; i < method->parameter_count; ++i)
        {
            const auto* t = method->parameters[i];
            if (scalar(t))
                continue;
            if (i + receiver >= 8 || t->is_by_ref() || (t->ele_type != metadata::RtElementType::Class && t->ele_type != metadata::RtElementType::SZArray))
                return false;
            mask |= uint8_t(1u << (i + receiver));
        }
        if (!mask && method->return_type->ele_type != metadata::RtElementType::I4)
            return false;
        auto* pc = methodBody.code;
        auto* end = pc + methodBody.code_size;
        bool loop = false, branch = false;
        const uint8_t* prefix = pc;
        while (pc < end)
        {
            const il::OpCodeInfo* op = nullptr;
            size_t size;
            if (!il::OpCodes::try_decode_opcode_info(pc, end, op) || !il::OpCodes::try_get_opcode_size(pc, end, op, size))
                return false;
            unsigned b = *pc;
            if (b >= 0x2b && b <= 0x44)
            {
                branch = true;
                if ((pc[size - 1] & 0x80) != 0)
                {
                    int64_t delta = static_cast<int8_t>(pc[1]);
                    if (size == 5)
                        delta = int64_t(uint32_t(pc[1]) | (uint32_t(pc[2]) << 8) | (uint32_t(pc[3]) << 16) | (uint32_t(pc[4]) << 24)) - (int64_t(1) << 32);
                    if ((pc + size - prefix) + delta < 0)
                        return false;
                    loop = true;
                }
            }
            else if (!branch && (b == 0x73 || b == 0x8d))
            {
                // Constructors and array allocation remain exclusive. No branch
                // may re-enter the prologue after acquiring shared execution.
                deferred = graph = true;
                prefix = pc + size;
            }
            else if ((mask || deferred) && (b == 0x7b || b == 0x7d))
            {
                // Reference loads open the receiver set and require per-object synchronization.
                uint32_t token = uint32_t(pc[1]) | (uint32_t(pc[2]) << 8) | (uint32_t(pc[3]) << 16) | (uint32_t(pc[4]) << 24);
                if (method->generic_method || method->generic_container)
                    return false;
                auto field = mod->get_field_by_token(metadata::RtToken::decode(token), {}, nullptr);
                if (field.is_err() || (field.unwrap()->flags & 0x10))
                    return false;
                auto* type = field.unwrap()->type_sig;
                if (!scalar(type))
                {
                    if (type->is_by_ref() || (type->ele_type != metadata::RtElementType::Class && type->ele_type != metadata::RtElementType::SZArray))
                        return false;
                    graph = true;
                }
                writer |= b == 0x7d;
            }
            else if ((mask || deferred) && b == 0x9a)
                graph = true;
            else if ((mask || deferred) && (b == 0x14 || b == 0x94 || b == 0x96 || b == 0x98 || b == 0x99 || (b >= 0x9e && b <= 0xa1) || b == 0x8e ||
                                            (b >= 0x69 && b <= 0x6c) || (b >= 0x21 && b <= 0x23)))
                writer |= b >= 0x9e && b <= 0xa1;
            else if (!(b == 0 || (b >= 2 && b <= 0x0e) || b == 0x11 || b == 0x13 || (b >= 0x15 && b <= 0x20) || b == 0x25 || b == 0x26 || b == 0x2a ||
                       (b >= 0x58 && b <= 0x5a) || (b >= 0x5f && b <= 0x66) || (b == 0xfe && pc[1] >= 1 && pc[1] <= 5)))
                return false;
            pc += size;
        }
        return loop;
    };
    const bool valid = eligible();
    info->isolated_loop = valid && !mask && !deferred;
    info->heap_deferred = valid && deferred;
    info->heap_arguments = valid ? mask : 0;
    info->heap_writer = writer;
    info->heap_graph = valid && graph;
}

// Forward a local to its unique same-width consumer. Work backwards so
// overwrites kill liveness. Unknown operations and live-out slots fence
// the analysis. Only address-free kernels without EH enter this pass.
static void forward_kernel_locals(BasicBlock& block, size_t locals)
{
    struct Use
    {
        uint16_t* input;
        size_t at;
        unsigned width;
    };

    constexpr unsigned unknown = ~0u;
    Use uses[64] = {};
    size_t writes[64] = {};
    for (auto& use : uses)
        if (!block.eval_stack.empty())
            use.width = unknown;
    for (size_t i = block.insts.size(); i > 0; --i)
    {
        auto* inst = block.insts[i - 1];
        auto read = [&](uint16_t& src, unsigned width)
        {
            if (src < locals || src >= 64)
                return;
            auto& u = uses[src];
            if (u.width)
                u.width = unknown;
            else
                u = {&src, i, width};
        };
        auto write = [&](uint16_t dst)
        {
            if (dst < 64)
            {
                uses[dst] = {};
                writes[dst] = i;
            }
        };
        auto copy = [&](uint16_t& src, uint16_t dst, unsigned width)
        {
            if (src < locals && dst >= locals && dst < 64)
            {
                auto& u = uses[dst];
                if (u.width == width && (!writes[src] || writes[src] >= u.at))
                {
                    *u.input = src;
                    inst->byte_size = 0;
                }
            }
            write(dst);
            read(src, width);
        };
        auto opcode = static_cast<OpCodeEnum>(*reinterpret_cast<const uint16_t*>(inst->data()));
        switch (opcode)
        {
#define OPERANDS(name, action)                                 \
    case OpCodeEnum::name:                                     \
    {                                                          \
        auto& ir = *reinterpret_cast<ll::name*>(inst->data()); \
        action;                                                \
        break;                                                 \
    }
            OPERANDS(AddI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(SubI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(MulI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(AndI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(OrI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(XorI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(ShrI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(ShrUnI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(ShlI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(CgtI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(CltI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(CeqI4, write(ir.dst); read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BltI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BgtI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BeqI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BleI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BgeI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BneUnI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BgeUnI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BgtUnI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BleUnI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(BltUnI4, read(ir.arg1, 4); read(ir.arg2, 4))
            OPERANDS(LdLocI4, copy(ir.src, ir.dst, 4))
            OPERANDS(StLocI4, write(ir.dst); read(ir.src, 4))
            OPERANDS(LdfldI4, write(ir.dst); read(ir.obj, sizeof(void*)))
            OPERANDS(LdfldI8, write(ir.dst); read(ir.obj, sizeof(void*)))
            OPERANDS(StfldI4, read(ir.obj, sizeof(void*)); read(ir.value, 4))
            OPERANDS(LdelemI4, write(ir.dst); read(ir.arr, sizeof(void*)); read(ir.index, 4))
            OPERANDS(LdelemI8, write(ir.dst); read(ir.arr, sizeof(void*)); read(ir.index, 4))
            OPERANDS(StelemI4, read(ir.arr, sizeof(void*)); read(ir.index, 4); read(ir.value, 4))
            OPERANDS(LdLocI8, copy(ir.src, ir.dst, 8))
            OPERANDS(StLocI8, write(ir.dst); read(ir.src, 8))
            OPERANDS(StfldI8, read(ir.obj, sizeof(void*)); read(ir.value, 8))
            OPERANDS(StelemI8, read(ir.arr, sizeof(void*)); read(ir.index, 4); read(ir.value, 8))
            OPERANDS(LdcI4I2, write(ir.dst))
            OPERANDS(LdcI4I4, write(ir.dst))
            OPERANDS(RetI4, read(ir.src, 4))
#undef OPERANDS
        case OpCodeEnum::Br:
            break;
        default:
            for (auto& u : uses)
                u.width = unknown;
            break;
        }
    }
}

// I4 and I8 copies preserve all bits they write (including floating point
// and reference slots). Narrow loads, extension and multi-slot moves do not.
template <typename Store, typename Load>
static bool is_redundant_reload(const EncodedInstruction* store, const EncodedInstruction* load)
{
    const auto* a = reinterpret_cast<const Store*>(store->data());
    const auto* b = reinterpret_cast<const Load*>(load->data());
    return a->src == b->dst && a->dst == b->src;
}

void InstructionPasses::remove_redundant_copies(BasicBlock& block)
{
    auto& instructions = block.insts;
    const size_t count = instructions.size();
    if (count < 2)
        return;
    size_t kept = 0;
    auto previous = OpCodeEnum::Illegal;
    for (size_t i = 0; i < count; ++i)
    {
        auto* inst = instructions[i];
        const auto op = static_cast<OpCodeEnum>(*reinterpret_cast<const uint16_t*>(inst->data()));
        if ((op == OpCodeEnum::LdLocI4 && previous == OpCodeEnum::StLocI4 && is_redundant_reload<ll::StLocI4, ll::LdLocI4>(instructions[kept - 1], inst)) ||
            (op == OpCodeEnum::LdLocI8 && previous == OpCodeEnum::StLocI8 && is_redundant_reload<ll::StLocI8, ll::LdLocI8>(instructions[kept - 1], inst)))
            continue;
        if (kept != i)
            *instructions.get_mut_ref(kept) = inst;
        ++kept;
        previous = op;
    }
    instructions.resize_uninitialized(kept);
}

RtResultVoid Transformer::build_codes(RtInterpMethodInfo* interp_method)
{
    classify_kernel(interp_method, _method, _mod, *_method_body);
    if (!interp_method->heap_deferred && (interp_method->isolated_loop || interp_method->heap_arguments))
        for (BasicBlock* b = _basic_blocks; b; b = b->next_bb)
            forward_kernel_locals(*b, _total_arg_and_local_stack_object_size);
    size_t byte_size = 0;
    size_t instruction_count = 0;
    // Keep every original location for debugging and AOT exception handoff.
    metadata::PdbImage* pdb = _mod->get_pdb_image();
    const bool resume = !_method_body->exception_clauses.empty() && _method->invoker_type == metadata::RtInvokerType::Aot;
    const uint32_t passes = pdb || resume ? 0 : InstructionPasses::enabled;
    for (BasicBlock* block = _basic_blocks; block; block = block->next_bb)
    {
        InstructionPasses::run(*block, passes);
        block->ir_offset = static_cast<int32_t>(byte_size);

        for (EncodedInstruction* inst : block->insts)
        {
            if (inst->byte_size > INT32_MAX - byte_size)
                RET_ERR(RtErr::ExecutionEngine);
            inst->ir_offset = static_cast<int32_t>(byte_size);
            byte_size += inst->byte_size;
            instruction_count += inst->byte_size != 0;
        }
    }

    // All block offsets are now stable. Patch only fields registered at emission.
    for (const BranchPatch& patch : _branch_patches)
    {
        const int64_t distance = static_cast<int64_t>(patch.target->ir_offset) - patch.source->ir_offset;
        if (distance < INT32_MIN || distance > INT32_MAX)
            RET_ERR(RtErr::ExecutionEngine);
        const int32_t relative_offset = static_cast<int32_t>(distance);
        assert(patch.byte_offset + sizeof(relative_offset) <= patch.source->byte_size);
        std::memcpy(patch.source->data() + patch.byte_offset, &relative_offset, sizeof(relative_offset));
    }

    alloc::MemPool& pool = _mod->get_mem_pool();
    auto* codes = pool.calloc_any<uint8_t>(byte_size);
    interp_method->codes = codes;
    interp_method->code_size = static_cast<uint32_t>(byte_size);
    auto* mappings = pdb ? pool.calloc_any<metadata::IR2ILMapEntry>(instruction_count) : nullptr;
    // Ordinary interpreted methods do not pay for AOT deoptimization metadata.
    auto* resume_entries = resume ? pool.calloc_any<RtInterpResumeEntry>(instruction_count) : nullptr;
    uint32_t resume_count = 0;
    size_t index = 0;
    for (BasicBlock* block = _basic_blocks; block; block = block->next_bb)
    {
        for (const EncodedInstruction* inst : block->insts)
        {
            if (!inst->byte_size)
                continue;
            std::memcpy(codes + inst->ir_offset, inst->data(), inst->byte_size);
            if (mappings)
                mappings[index++] = {inst->il_offset, inst->ir_offset};
            if (resume_entries && inst->il_offset >= 0)
                resume_entries[resume_count++] = {static_cast<uint32_t>(inst->il_offset), static_cast<uint32_t>(inst->ir_offset)};
        }
    }
    if (pdb)
        pdb->add_ir2il_map_for_method(_method, {{mappings, instruction_count}});
    interp_method->exception_resume_entries = resume_entries;
    interp_method->exception_resume_entry_count = resume_count;
    RET_VOID_OK();
}

} // namespace interp
} // namespace leanclr
