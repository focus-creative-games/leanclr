#pragma once

namespace leanclr::bcl
{
// Published by the runtime initializer before managed execution or worker startup.
struct TraceFlags
{
    bool reflection;
    bool dynamic;
    bool exception;
    bool runtime_type;
};

extern TraceFlags trace_flags;
} // namespace leanclr::bcl
