#include "alloc/general_allocation.h"
#include "host/services.h"
#include "interp/il_opcodes.h"
#include "interp/interpreter.h"
#include "interp/instruction_passes.h"
#include <chrono>
#include "interp/ll_opcodes.h"
#include "metadata/module_def.h"
#include "vm/assembly.h"
#include "vm/method.h"
#include "vm/runtime.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace leanclr;
namespace il = interp::il;
namespace ll = interp::ll;
static std::vector<std::string> paths;

static bool load(const char* name, const char* extension, host::FileData& data)
{
    for (const auto& dir : paths)
    {
        std::ifstream file(dir + "/" + name + "." + extension, std::ios::binary | std::ios::ate);
        if (!file)
            continue;
        const auto length = file.tellg();
        if (length <= 0)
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
    return false;
}

int main(int argc, char** argv)
{
    if (argc < 3)
        return 1;
    if (std::strcmp(argv[argc - 1], "--no-passes") == 0)
    {
        interp::InstructionPasses::enabled = 0;
        --argc;
    }
    paths.assign(argv + 2, argv + argc);
    long long translate_ns = 0;
    size_t bytes = 0;
    if (!host::Services::set_file_loader(load) || vm::Runtime::initialize().is_err())
        return 1;
    auto assembly = vm::Assembly::load_by_name(argv[1]);
    if (assembly.is_err())
        return 1;
    auto* mod = assembly.unwrap()->mod;
    std::printf("H %s %u\n", OPCODE_HASH, mod->get_method_count());
    unsigned long long cil[512]{};
    unsigned long long ir[static_cast<size_t>(ll::OpCodeEnum::__Count)]{};
    for (uint32_t rid = 1; rid <= mod->get_method_count(); ++rid)
    {
        auto result = mod->read_method_body(0x06000000u | rid);
        if (result.is_err())
            return 2;
        auto& body = result.unwrap();
        if (!body)
            continue;
        size_t count = 0;
        const auto* end = body->code + body->code_size;
        for (const auto* pc = body->code; pc < end;)
        {
            const il::OpCodeInfo* op;
            size_t size;
            if (!il::OpCodes::try_decode_opcode_info(pc, end, op) || !il::OpCodes::try_get_opcode_size(pc, end, op, size) || !size)
                return 2;
            ++cil[*pc == 0xfe ? 256 + pc[1] : *pc];
            ++count;
            pc += size;
        }
        auto method = mod->get_method_by_rid(rid);
        if (method.is_err())
        {
            std::printf("M %u %zu resolve_%d\n", rid, count, static_cast<int>(method.unwrap_err()));
            continue;
        }
        if (vm::Method::contains_not_instantiated_generic_param(method.unwrap()))
        {
            std::printf("M %u %zu open_generic\n", rid, count);
            continue;
        }
        auto start = std::chrono::steady_clock::now();
        auto info = interp::Interpreter::init_interpreter_method(method.unwrap());
        translate_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
        if (info.is_err())
        {
            std::printf("M %u %zu transform_%d\n", rid, count, static_cast<int>(info.unwrap_err()));
            continue;
        }
        const auto* pc = info.unwrap()->codes;
        size_t remaining = info.unwrap()->code_size;
        bytes += remaining;
        while (remaining)
        {
            uint16_t code;
            if (remaining < sizeof(code))
                return 3;
            std::memcpy(&code, pc, sizeof(code));
            auto op = static_cast<ll::OpCodeEnum>(code);
            if (op >= ll::OpCodeEnum::__Count || op == ll::OpCodeEnum::Illegal)
                return 3;
            size_t size = ll::OpCodes::get_instruction_size(op);
            if (size > remaining)
                return 3;
            if (op == ll::OpCodeEnum::Switch)
            {
                const auto n = reinterpret_cast<const ll::Switch*>(pc)->num_targets;
                if (n > (remaining - size) / sizeof(int32_t))
                    return 3;
                size += n * sizeof(int32_t);
            }
            ++ir[code];
            pc += size;
            remaining -= size;
        }
        std::printf("M %u %zu ok\n", rid, count);
    }
    std::fprintf(stderr, "%zu %lld\n", bytes, translate_ns);
    for (size_t i = 0; i < 512; ++i)
        if (cil[i])
            std::printf("C %zu %llu\n", i, cil[i]);
    for (size_t i = 0; i < static_cast<size_t>(ll::OpCodeEnum::__Count); ++i)
        std::printf("L %zu %llu\n", i, ir[i]);
}
