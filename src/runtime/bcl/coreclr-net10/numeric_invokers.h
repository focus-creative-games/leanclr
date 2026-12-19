#pragma once
#include "interp/eval_stack_op.h"
#include <type_traits>
#include <utility>

namespace leanclr::bcl
{
// The interpreter unpacks evaluation slots. LeanAOT calls the same typed function directly.
template <auto Function>
struct ScalarInvoker;

template <class R, class... A, R (*Function)(A...) noexcept>
struct ScalarInvoker<Function>
{
    template <size_t... I>
    static R call(const interp::RtStackObject* args, std::index_sequence<I...>) noexcept
    {
        return Function(interp::EvalStackOp::get_param<A>(args, I)...);
    }

    static RtResultVoid run(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                            interp::RtStackObject* ret) noexcept
    {
        auto result = call(args, std::index_sequence_for<A...>{});
        if constexpr (std::is_same_v<R, RtResultVoid>)
            return result;
        else
        {
            if (result.is_err())
                RET_ERR(result.unwrap_err());
            interp::EvalStackOp::set_return(ret, result.unwrap());
            RET_VOID_OK();
        }
    }
};
} // namespace leanclr::bcl
