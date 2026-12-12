#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include <cstring>
#include <utility>
#include "winsock.h"
#include "vm/execution.h"
#include "interp/eval_stack_op.h"
#include "platform/rt_sys.h"
#include "vm/pinvoke.h"

#ifdef LEANCLR_PLATFORM_WIN
#include <winsock2.h>
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <unistd.h>
#include <cerrno>
#endif
namespace leanclr::pinvokes
{
namespace
{
template <auto Native>
struct SocketCall;

template <typename R, typename... A, R (*Native)(A...)>
struct SocketCall<Native>
{
    template <size_t... I>
    static R invoke(const interp::RtStackObject* args, std::index_sequence<I...>)
    {
        return Native(interp::EvalStackOp::get_param<A>(args, I)...);
    }

    static RtResultVoid run(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                            interp::RtStackObject* ret) noexcept
    {
        interp::EvalStackOp::set_return(ret, invoke(args, std::index_sequence_for<A...>{}));
        RET_VOID_OK();
    }
};

int startup(int16_t version, void* data)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::WSAStartup(version, static_cast<WSADATA*>(data));
#else
    if (!data)
        return 10014;
    if (version != 0x202)
        return 10092;
    std::memset(data, 0, 408);
    uint16_t versions[2] = {0x202, 0x202};
    std::memcpy(data, versions, sizeof(versions));
    return 0;
#endif
}

int cleanup()
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::WSACleanup();
#else
    return 0;
#endif
}

intptr_t create_socket(int family, int type, int protocol, void* info, uint32_t group, uint32_t flags)
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<intptr_t>(::WSASocketW(family, type, protocol, static_cast<WSAPROTOCOL_INFOW*>(info), group, flags));
#else
    if (info || group || (flags & ~0x81u) || (family != 2 && family != 23) || (type != 1 && type != 2))
    {
        platform::RtSys::set_last_win32_error(10045);
        return -1;
    }
    int fd = ::socket(family == 2 ? AF_INET : AF_INET6, (type == 1 ? SOCK_STREAM : SOCK_DGRAM) | SOCK_CLOEXEC, protocol);
    if (fd < 0)
        platform::RtSys::set_last_win32_error(errno == EMFILE ? 10024 : errno == ENOBUFS ? 10055 : 10043);
    return fd;
#endif
}
#ifndef LEANCLR_PLATFORM_WIN
int socket_error(int e)
{
    switch (e)
    {
    case EBADF:
    case ENOTSOCK:
        return 10038;
    case EACCES:
        return 10013;
    case EINTR:
        return 10004;
    case EAGAIN:
        return 10035;
    case EINPROGRESS:
        return 10036;
    case ECONNREFUSED:
        return 10061;
    case ECONNRESET:
    case EPIPE:
        return 10054;
    case ETIMEDOUT:
        return 10060;
    case EADDRINUSE:
        return 10048;
    case EADDRNOTAVAIL:
        return 10049;
    case EAFNOSUPPORT:
        return 10047;
    case ENETUNREACH:
        return 10051;
    case ENOTCONN:
        return 10057;
    case EHOSTUNREACH:
        return 10065;
    case EMSGSIZE:
        return 10040;
    case ENOBUFS:
        return 10055;
    default:
        return 10022;
    }
}
#endif

template <class F>
auto socket_operation(F call)
{
    decltype(call()) value;
    int error = 0;
    {
        vm::NativeWaitScope wait;
        value = call();
        if (value == static_cast<decltype(value)>(-1))
        {
#ifdef LEANCLR_PLATFORM_WIN
            error = ::WSAGetLastError();
#else
            error = socket_error(errno);
#endif
        }
    }
    platform::RtSys::set_last_win32_error(error);
    return value;
}

int close_socket(intptr_t fd)
{
#ifdef LEANCLR_PLATFORM_WIN
    return socket_operation([&] { return ::closesocket(fd); });
#else
    return socket_operation([&] { return ::close(fd); });
#endif
}

int ioctl_socket(intptr_t fd, int32_t cmd, uint32_t* value)
{
#ifdef LEANCLR_PLATFORM_WIN
    return socket_operation([&] { return ::ioctlsocket(fd, cmd, reinterpret_cast<u_long*>(value)); });
#else
    unsigned long request;
    switch (static_cast<uint32_t>(cmd))
    {
    case 0x8004667e:
        request = FIONBIO;
        break;
    case 0x4004667f:
        request = FIONREAD;
        break;
    default:
        platform::RtSys::set_last_win32_error(10045);
        return -1;
    }
    return socket_operation([&] { return ::ioctl(fd, request, value); });
#endif
}

int listen_socket(intptr_t fd, int backlog)
{
    return socket_operation([&] { return ::listen(fd, backlog); });
}

int shutdown_socket(intptr_t fd, int how)
{
    return socket_operation([&] { return ::shutdown(fd, how); });
}

template <bool Connect>
int address_operation(intptr_t fd, const uint8_t* address, int length)
{
    sockaddr_storage storage{};
    if (!address || length < 2 || static_cast<size_t>(length) > sizeof(storage))
    {
        platform::RtSys::set_last_win32_error(10014);
        return -1;
    }
    std::memcpy(&storage, address, length);
#ifndef LEANCLR_PLATFORM_WIN
    if (storage.ss_family == 23)
        storage.ss_family = AF_INET6;
    else if (storage.ss_family != 2)
    {
        platform::RtSys::set_last_win32_error(10047);
        return -1;
    }
#endif
    auto* addr = reinterpret_cast<sockaddr*>(&storage);
    return socket_operation([&] { return Connect ? ::connect(fd, addr, length) : ::bind(fd, addr, length); });
}

int connect_socket(intptr_t fd, const uint8_t* address, int size, intptr_t input, intptr_t output, intptr_t sqos, intptr_t gqos)
{
    if (input || output || sqos || gqos)
    {
        platform::RtSys::set_last_win32_error(10045);
        return -1;
    }
    return address_operation<true>(fd, address, size);
}

template <int Kind>
intptr_t name_operation(intptr_t fd, uint8_t* address, int* length)
{
    sockaddr_storage storage{};
    if (!address || !length || *length < 2)
    {
        platform::RtSys::set_last_win32_error(10014);
        return -1;
    }
#ifdef LEANCLR_PLATFORM_WIN
    int size = sizeof(storage);
#else
    socklen_t size = sizeof(storage);
#endif
    auto* addr = reinterpret_cast<sockaddr*>(&storage);
    auto result = socket_operation(
        [&]() -> intptr_t
        {
            if constexpr (Kind == 0)
                return static_cast<intptr_t>(::accept(fd, addr, &size));
            if constexpr (Kind == 1)
                return ::getsockname(fd, addr, &size);
            return ::getpeername(fd, addr, &size);
        });
    if (result != -1)
    {
        if (size > static_cast<unsigned>(*length))
        {
            if constexpr (Kind == 0)
                close_socket(result);
            platform::RtSys::set_last_win32_error(10014);
            return -1;
        }
#ifndef LEANCLR_PLATFORM_WIN
        if (storage.ss_family == AF_INET6)
            storage.ss_family = 23;
#endif
        std::memcpy(address, &storage, size);
        *length = static_cast<int>(size);
    }
    return result;
}

int local_name(intptr_t fd, uint8_t* address, int* length)
{
    return static_cast<int>(name_operation<1>(fd, address, length));
}

int peer_name(intptr_t fd, uint8_t* address, int* length)
{
    return static_cast<int>(name_operation<2>(fd, address, length));
}

template <bool Send>
int transfer(intptr_t fd, char* data, int length, int flags)
{
    if (length < 0 || (flags & ~7))
    {
        platform::RtSys::set_last_win32_error(10022);
        return -1;
    }
    return static_cast<int>(socket_operation(
        [&]
        {
            if constexpr (Send)
            {
#ifndef LEANCLR_PLATFORM_WIN
                flags |= MSG_NOSIGNAL;
#endif
                return ::send(fd, data, length, flags);
            }
            return ::recv(fd, data, length, flags);
        }));
}

} // namespace

void register_winsock()
{
    vm::PInvokes::register_pinvoke("Interop/Winsock::<ioctlsocket>g____PInvoke|10_0", nullptr, SocketCall<ioctl_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<ioctlsocket>g____PInvoke|11_0", nullptr, SocketCall<ioctl_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<closesocket>g____PInvoke|3_0", nullptr, SocketCall<close_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<bind>g____PInvoke|1_0", nullptr, SocketCall<address_operation<false>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<listen>g____PInvoke|12_0", nullptr, SocketCall<listen_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getsockname>g____PInvoke|5_0", nullptr, SocketCall<local_name>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getpeername>g____PInvoke|4_0", nullptr, SocketCall<peer_name>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<shutdown>g____PInvoke|26_0", nullptr, SocketCall<shutdown_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSAConnect>g____PInvoke|38_0", nullptr, SocketCall<connect_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<accept>g____PInvoke|0_0", nullptr, SocketCall<name_operation<0>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<send>g____PInvoke|17_0", nullptr, SocketCall<transfer<true>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<recv>g____PInvoke|13_0", nullptr, SocketCall<transfer<false>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::WSAStartup", nullptr, SocketCall<startup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::WSACleanup", nullptr, SocketCall<cleanup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSASocketW>g____PInvoke|54_0", nullptr, SocketCall<create_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSASocketW>g____PInvoke|55_0", nullptr, SocketCall<create_socket>::run);
}
} // namespace leanclr::pinvokes
#endif
