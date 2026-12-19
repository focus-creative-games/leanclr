#pragma once
#include "icall_base.h"
#include "vm/rt_managed_types.h"

namespace leanclr::icalls
{
RtResult<bool> dns_by_name(vm::RtString* input, vm::RtString** name, vm::RtArray** aliases, vm::RtArray** ips, int32_t hint) noexcept;
RtResult<bool> dns_by_address(vm::RtString* input, vm::RtString** name, vm::RtArray** aliases, vm::RtArray** ips, int32_t hint) noexcept;
RtResult<bool> dns_hostname(vm::RtString** name) noexcept;
RtResult<int32_t> unix_domain_name(vm::RtArray* buffer, int32_t count) noexcept;
RtResult<int32_t> unix_host_name(vm::RtArray* buffer, int32_t count) noexcept;
} // namespace leanclr::icalls
