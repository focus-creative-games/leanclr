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

template <bool Reverse>
static RtResultVoid lookup(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                           interp::RtStackObject* ret) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    using interp::EvalStackOp;
    auto* input = EvalStackOp::get_param<vm::RtString*>(args, 0);
    auto** name = EvalStackOp::get_param<vm::RtString**>(args, 1);
    auto** aliases = EvalStackOp::get_param<vm::RtArray**>(args, 2);
    auto** ips = EvalStackOp::get_param<vm::RtArray**>(args, 3);
    *name = nullptr;
    *aliases = nullptr;
    *ips = nullptr;
    ret->i32 = 0;
    if (!input || !socket_host_ready())
        RET_VOID_OK();
    utils::Utf8StringBuilder text(vm::String::get_chars_ptr(input), static_cast<size_t>(vm::String::get_length(input)));
    std::string host(text.get_const_chars());
    if (host.empty())
    {
        char local[NI_MAXHOST]{};
        if (gethostname(local, sizeof(local) - 1) != 0)
            RET_VOID_OK();
        host = local;
    }
    std::vector<std::string> addresses;
    if (!resolve(host, Reverse, EvalStackOp::get_param<int32_t>(args, 4), addresses))
        RET_VOID_OK();
    *name = vm::String::create_string_from_utf8cstr(host.c_str());
    UNWRAP_OR_RET_ERR_ON_FAIL(*aliases, to_strings({}));
    UNWRAP_OR_RET_ERR_ON_FAIL(*ips, to_strings(addresses));
    ret->i32 = 1;
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

static RtResultVoid hostname(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                             interp::RtStackObject* ret) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    auto** name = interp::EvalStackOp::get_param<vm::RtString**>(args, 0);
    char local[NI_MAXHOST]{};
    ret->i32 = socket_host_ready() && gethostname(local, sizeof(local) - 1) == 0;
    *name = ret->i32 ? vm::String::create_string_from_utf8cstr(local) : nullptr;
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

#if !LEANCLR_PLATFORM_PORTABLE && !defined(__ANDROID__) && (defined(__linux__) || defined(__APPLE__))
template <bool Domain>
static RtResultVoid unix_network_name(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                                      interp::RtStackObject* ret) noexcept
{
    auto* buffer = static_cast<vm::RtArray*>(args[0].obj);
    const int32_t count = args[1].i32;
    if (!buffer || count <= 0 || count > buffer->length)
        RET_ERR(RtErr::Argument);
    auto* output = vm::Array::get_array_data_start_as<char>(buffer);
    ret->i32 = Domain ? getdomainname(output, static_cast<size_t>(count)) : gethostname(output, static_cast<size_t>(count));
    RET_VOID_OK();
}
#endif

utils::Span<vm::InternalCallEntry> dns_internal_calls()
{
    static vm::InternalCallEntry entries[] = {
#if !LEANCLR_PLATFORM_PORTABLE && !defined(__ANDROID__) && (defined(__linux__) || defined(__APPLE__))
        {"System.Net.NetworkInformation.CommonUnixIPGlobalProperties::getdomainname(System.Byte[],System.Int32)", nullptr, unix_network_name<true>},
        {"System.Net.NetworkInformation.CommonUnixIPGlobalProperties::gethostname(System.Byte[],System.Int32)", nullptr, unix_network_name<false>},
#endif
        {"System.Net.Dns::GetHostByName_icall(System.String,System.String&,System.String[]&,System.String[]&,System.Int32)", nullptr, lookup<false>},
        {"System.Net.Dns::GetHostByAddr_icall(System.String,System.String&,System.String[]&,System.String[]&,System.Int32)", nullptr, lookup<true>},
        {"System.Net.Dns::GetHostName_icall(System.String&)", nullptr, hostname}};
    return {entries, std::size(entries)};
}
} // namespace leanclr::icalls
