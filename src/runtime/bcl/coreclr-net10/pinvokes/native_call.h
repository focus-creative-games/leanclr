#pragma once

#include <type_traits>
#include <utility>
#include "interp/eval_stack_op.h"

namespace leanclr::pinvokes
{
template <auto Native>
struct NativeCall;

template <typename R, typename... A, R (*Native)(A...)>
struct NativeCall<Native>
{
    static_assert(((sizeof(A) <= sizeof(interp::RtStackObject)) && ...), "NativeCall arguments must each fit in a single stack slot");

    template <size_t... I>
    static R invoke(const interp::RtStackObject* args, std::index_sequence<I...>)
    {
        return Native(interp::EvalStackOp::get_param<A>(args, I)...);
    }

    static RtResultVoid run(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                            interp::RtStackObject* ret) noexcept
    {
        if constexpr (std::is_void_v<R>)
            invoke(args, std::index_sequence_for<A...>{});
        else
            interp::EvalStackOp::set_return(ret, invoke(args, std::index_sequence_for<A...>{}));
        RET_VOID_OK();
    }
};
} // namespace leanclr::pinvokes
