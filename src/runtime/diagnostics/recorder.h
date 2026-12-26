#pragma once
#include "build_config.h"
#if LEANCLR_DIAGNOSTICS
#include "public/diagnostics.h"

namespace leanclr
{
namespace metadata
{
struct RtMethodInfo;
}

namespace diagnostics
{
// Nonzero only while collecting methods on the runtime owner thread.
#if defined(LEANCLR_STATIC)
extern thread_local uint32_t active;
#else
// DLL consumers must query the runtime's TLS, not create a second TLS slot.
LEANCLR_API uint32_t active_id_v1() noexcept;

struct ActiveSession
{
    operator uint32_t() const noexcept
    {
        return active_id_v1();
    }
};

inline constexpr ActiveSession active{};
#endif

struct Body
{
    const char* name;
    uint32_t token;
    uint32_t level;
    uint32_t body_id = 0;
    uint8_t mvid[16] = {};
};

LEANCLR_API uint64_t enter_v1(const metadata::RtMethodInfo* method, const Body* body, uint32_t backend) noexcept;
LEANCLR_API void leave_v1(uint64_t ticket, uint32_t outcome) noexcept;
LEANCLR_API void site_v1(uint64_t ticket, uint32_t offset) noexcept;
bool handoff(uint64_t ticket, uint32_t il) noexcept;
void interp_site(uint32_t offset) noexcept;
void shutdown() noexcept;

#if LEANCLR_DIAG_METHODS
// Static descriptors never require resolving metadata merely to profile a call.
class AotScope
{
    uint64_t ticket_;
    uint32_t result_ = LEANCLR_DIAG_ERROR;

  public:
    AotScope(const Body& body, const metadata::RtMethodInfo* method) noexcept : ticket_(active ? enter_v1(method, &body, LEANCLR_DIAG_AOT) : 0)
    {
    }

    AotScope(const AotScope&) = delete;

    ~AotScope()
    {
        if (ticket_)
            leave_v1(ticket_, result_);
    }

    void success() noexcept
    {
        result_ = LEANCLR_DIAG_SUCCESS;
    }

    uint64_t ticket() const noexcept
    {
        return ticket_;
    }

    void site(uint32_t offset) const noexcept
    {
        if (ticket_)
            site_v1(ticket_, offset);
    }
};

// One checkpoint per execute_impl, including reverse calls. The interpreter
// dispatches nested calls without recursing on the native stack.
class InterpRun
{
    uint64_t top_ = 0;
    uint32_t owned_ = 0;

  public:
    void enter(const metadata::RtMethodInfo* method) noexcept
    {
        if (!active)
            return;
        uint64_t ticket = enter_v1(method, nullptr, LEANCLR_DIAG_INTERP);
        if (!ticket)
            return;
        if ((ticket >> 32) != (top_ >> 32))
            owned_ = 0;
        top_ = ticket;
        ++owned_;
    }

    void leave(uint32_t outcome) noexcept
    {
        if (!owned_)
            return;
        leave_v1(top_--, outcome);
        --owned_;
    }

    ~InterpRun()
    {
        while (owned_)
            leave(LEANCLR_DIAG_ERROR);
    }
};
#endif
} // namespace diagnostics
} // namespace leanclr
#endif
