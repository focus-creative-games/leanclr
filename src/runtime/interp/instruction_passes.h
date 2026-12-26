#pragma once

#include "transformer.h"

namespace leanclr
{
namespace interp
{
// Configure before translating methods. Existing method bodies are immutable.
class InstructionPasses
{
  public:
    enum : uint32_t
    {
        RemoveRedundantCopies = 1u << 0,
    };

    static inline uint32_t enabled = RemoveRedundantCopies;

    static void run(BasicBlock& block, uint32_t mask)
    {
        if (mask & RemoveRedundantCopies)
            remove_redundant_copies(block);
    }

  private:
    static void remove_redundant_copies(BasicBlock& block);
};
} // namespace interp
} // namespace leanclr
