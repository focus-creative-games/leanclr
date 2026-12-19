#include "build_config.h"
#if !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#undef interface
#undef min
#undef max
#elif !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_POSIX
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include "dns_api.h"
#include "typed_icall.h"
#include <string>
#include <vector>
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/internal_calls.h"
#include "vm/rt_array.h"
#include "vm/rt_string.h"
#include "utils/string_builder.h"

namespace leanclr::icalls
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
bool socket_host_ready()
{
#if LEANCLR_PLATFORM_WIN
    static const bool ready = []
    {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }();
    return ready;
#else
    return true;
#endif
}

static RtResult<vm::RtArray*> to_strings(const std::vector<std::string>& values)
{
    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(
        vm::RtArray*, array, LEANCLR_NEW_SZARRAY_FROM_ELE_KLASS_INTERNAL(vm::Class::get_corlib_types().cls_string, static_cast<int32_t>(values.size()), "DNS"));
    for (size_t i = 0; i < values.size(); ++i)
        vm::Array::set_array_data_at(array, static_cast<int32_t>(i), vm::String::create_string_from_utf8cstr(values[i].c_str()));
    RET_OK(array);
}

static bool resolve(std::string& host, bool reverse, int hint, std::vector<std::string>& addresses)
{
    vm::NativeScope release;
    addrinfo hints{};
    hints.ai_family = hint == 1 ? AF_INET : hint == 2 ? AF_INET6 : AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = reverse ? AI_NUMERICHOST : AI_CANONNAME;
    addrinfo* first = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &first) != 0)
        return false;
    char name[NI_MAXHOST]{};
    if (reverse)
    {
        if (getnameinfo(first->ai_addr, static_cast<socklen_t>(first->ai_addrlen), name, sizeof(name), nullptr, 0, NI_NAMEREQD) != 0)
        {
            freeaddrinfo(first);
            return false;
        }
        host = name;
    }
    else if (first->ai_canonname)
        host = first->ai_canonname;
    for (auto* entry = first; entry; entry = entry->ai_next)
    {
        if (getnameinfo(entry->ai_addr, static_cast<socklen_t>(entry->ai_addrlen), name, sizeof(name), nullptr, 0, NI_NUMERICHOST) == 0 &&
            std::find(addresses.begin(), addresses.end(), name) == addresses.end())
            addresses.emplace_back(name);
    }
    freeaddrinfo(first);
    return !addresses.empty();
}
#endif

static RtResult<bool> dns_lookup(vm::RtString* input, vm::RtString** name, vm::RtArray** aliases, vm::RtArray** ips, int32_t hint, bool reverse) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    if (!name || !aliases || !ips)
        RET_ERR(RtErr::NullReference);
    *name = nullptr;
    *aliases = nullptr;
    *ips = nullptr;

    if (!input || !socket_host_ready())
        RET_OK(false);
    utils::Utf8StringBuilder text(vm::String::get_chars_ptr(input), static_cast<size_t>(vm::String::get_length(input)));
    std::string host(text.get_const_chars());
    if (host.empty())
    {
        char local[NI_MAXHOST]{};
        if (gethostname(local, sizeof(local) - 1) != 0)
            RET_OK(false);
        host = local;
    }
    std::vector<std::string> addresses;
    if (!resolve(host, reverse, hint, addresses))
        RET_OK(false);
    *name = vm::String::create_string_from_utf8cstr(host.c_str());
    UNWRAP_OR_RET_ERR_ON_FAIL(*aliases, to_strings({}));
    UNWRAP_OR_RET_ERR_ON_FAIL(*ips, to_strings(addresses));
    RET_OK(true);
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

RtResult<bool> dns_by_name(vm::RtString* input, vm::RtString** name, vm::RtArray** aliases, vm::RtArray** ips, int32_t hint) noexcept
{
    return dns_lookup(input, name, aliases, ips, hint, false);
}

RtResult<bool> dns_by_address(vm::RtString* input, vm::RtString** name, vm::RtArray** aliases, vm::RtArray** ips, int32_t hint) noexcept
{
    return dns_lookup(input, name, aliases, ips, hint, true);
}

RtResult<bool> dns_hostname(vm::RtString** name) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    if (!name)
        RET_ERR(RtErr::NullReference);
    char local[NI_MAXHOST]{};
    bool ok = socket_host_ready() && gethostname(local, sizeof(local) - 1) == 0;
    *name = ok ? vm::String::create_string_from_utf8cstr(local) : nullptr;
    RET_OK(ok);
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

static RtResult<int32_t> unix_network_name(vm::RtArray* buffer, int32_t count, bool domain) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && !defined(__ANDROID__) && (defined(__linux__) || defined(__APPLE__))
    if (!buffer || count <= 0 || count > buffer->length)
        RET_ERR(RtErr::Argument);
    auto* output = vm::Array::get_array_data_start_as<char>(buffer);
    RET_OK(domain ? getdomainname(output, static_cast<size_t>(count)) : gethostname(output, static_cast<size_t>(count)));
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

RtResult<int32_t> unix_domain_name(vm::RtArray* buffer, int32_t count) noexcept
{
    return unix_network_name(buffer, count, true);
}

RtResult<int32_t> unix_host_name(vm::RtArray* buffer, int32_t count) noexcept
{
    return unix_network_name(buffer, count, false);
}

utils::Span<vm::InternalCallEntry> dns_internal_calls()
{
    static vm::InternalCallEntry entries[] = {
#if !LEANCLR_PLATFORM_PORTABLE && !defined(__ANDROID__) && (defined(__linux__) || defined(__APPLE__))
        {"System.Net.NetworkInformation.CommonUnixIPGlobalProperties::getdomainname(System.Byte[],System.Int32)", (vm::InternalCallFunction)&unix_domain_name,
         TypedICall<unix_domain_name>::run},
        {"System.Net.NetworkInformation.CommonUnixIPGlobalProperties::gethostname(System.Byte[],System.Int32)", (vm::InternalCallFunction)&unix_host_name,
         TypedICall<unix_host_name>::run},
#endif
        {"System.Net.Dns::GetHostByName_icall(System.String,System.String&,System.String[]&,System.String[]&,System.Int32)",
         (vm::InternalCallFunction)&dns_by_name, TypedICall<dns_by_name>::run},
        {"System.Net.Dns::GetHostByAddr_icall(System.String,System.String&,System.String[]&,System.String[]&,System.Int32)",
         (vm::InternalCallFunction)&dns_by_address, TypedICall<dns_by_address>::run},
        {"System.Net.Dns::GetHostName_icall(System.String&)", (vm::InternalCallFunction)&dns_hostname, TypedICall<dns_hostname>::run}};
    return {entries, std::size(entries)};
}
} // namespace leanclr::icalls
