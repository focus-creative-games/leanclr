#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL)
#include <cstring>
#include "native_call.h"
#include "winsock.h"
#include "vm/calli.h"
#include "platform/socket_async.h"
#include "utils/string_builder.h"
#include <cstdlib>
#include "vm/execution.h"
#include "platform/rt_sys.h"
#include "vm/pinvoke.h"

#ifdef LEANCLR_PLATFORM_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <winternl.h>
#else
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <unistd.h>
#include <cerrno>
#endif
namespace leanclr::pinvokes
{
namespace
{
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
    case EPROTONOSUPPORT:
        return 10043;
    case EOPNOTSUPP:
        return 10045;
    case EISCONN:
        return 10056;
    case ECONNABORTED:
        return 10053;
    case EFAULT:
        return 10014;
    case EMFILE:
    case ENFILE:
        return 10024;
    case ENOMEM:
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

intptr_t create_socket(int family, int type, int protocol, void* info, uint32_t group, uint32_t flags)
{
#ifdef LEANCLR_PLATFORM_WIN
    return socket_operation([&] { return static_cast<intptr_t>(::WSASocketW(family, type, protocol, static_cast<WSAPROTOCOL_INFOW*>(info), group, flags)); });
#else
    if (info || group || (flags & ~0x81u))
    {
        platform::RtSys::set_last_win32_error(10045);
        return -1;
    }
    if (family != 2 && family != 23)
    {
        platform::RtSys::set_last_win32_error(10047);
        return -1;
    }
    if (type != 1 && type != 2)
    {
        platform::RtSys::set_last_win32_error(10044);
        return -1;
    }
    return socket_operation([&] { return ::socket(family == 2 ? AF_INET : AF_INET6, (type == 1 ? SOCK_STREAM : SOCK_DGRAM) | SOCK_CLOEXEC, protocol); });
#endif
}

int close_socket(intptr_t fd)
{
#ifdef LEANCLR_PLATFORM_WIN
    return socket_operation([&] { return ::closesocket(fd); });
#else
#if defined(__linux__)
    platform::socket_async::closing(static_cast<int>(fd));
#endif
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
#if defined(__linux__)
        return socket_operation([&] { return platform::socket_async::set_nonblocking(fd, value); });
#endif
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

#ifndef LEANCLR_PLATFORM_WIN
bool native_option(int& level, int& option)
{
    if (level == 0xffff)
    {
        level = SOL_SOCKET;
        switch (option)
        {
        case 4:
            option = SO_REUSEADDR;
            break;
        case 8:
            option = SO_KEEPALIVE;
            break;
        case 0x20:
            option = SO_BROADCAST;
            break;
        case 0x80:
            option = SO_LINGER;
            break;
        case 0x1001:
            option = SO_SNDBUF;
            break;
        case 0x1002:
            option = SO_RCVBUF;
            break;
        case 0x1007:
            option = SO_ERROR;
            break;
        case 0x1008:
            option = SO_TYPE;
            break;
        default:
            return false;
        }
    }
    else if (level == 41 && option == 27)
    {
        level = IPPROTO_IPV6;
        option = IPV6_V6ONLY;
    }
    else if (level == 6 && option == 1)
    {
        level = IPPROTO_TCP;
        option = TCP_NODELAY;
    }
    else
        return false;
    return true;
}
#endif

int set_option(intptr_t fd, int level, int option, const char* value, int size)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::setsockopt(fd, level, option, value, size);
#else
    if (level == 0xffff && (option == 0x700b || option == 0x7010))
    {
        sockaddr_storage peer{};
        socklen_t len = sizeof(peer);
        return socket_operation([&] { return ::getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &len); });
    }
    if (!native_option(level, option))
    {
        platform::RtSys::set_last_win32_error(10042);
        return -1;
    }
    if (level == SOL_SOCKET && option == SO_LINGER)
    {
        uint16_t pair[2];
        if (!value || size != sizeof(pair))
        {
            platform::RtSys::set_last_win32_error(10014);
            return -1;
        }
        std::memcpy(pair, value, sizeof(pair));
        linger native{pair[0], pair[1]};
        return socket_operation([&] { return ::setsockopt(fd, level, option, &native, sizeof(native)); });
    }
    return socket_operation([&] { return ::setsockopt(fd, level, option, value, size); });
#endif
}

int get_option(intptr_t fd, int level, int option, char* value, int* size)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::getsockopt(fd, level, option, value, size);
#else
    if (!value || !size || *size < 0)
    {
        platform::RtSys::set_last_win32_error(10014);
        return -1;
    }
    if (!native_option(level, option))
    {
        platform::RtSys::set_last_win32_error(10042);
        return -1;
    }
    if (level == SOL_SOCKET && option == SO_LINGER)
    {
        if (*size < 4)
        {
            platform::RtSys::set_last_win32_error(10014);
            return -1;
        }
        linger native{};
        socklen_t n = sizeof(native);
        if (socket_operation([&] { return ::getsockopt(fd, level, option, &native, &n); }) < 0)
            return -1;
        uint16_t pair[2] = {static_cast<uint16_t>(native.l_onoff), static_cast<uint16_t>(native.l_linger)};
        std::memcpy(value, pair, sizeof(pair));
        *size = sizeof(pair);
        return 0;
    }
    socklen_t n = *size;
    int result = socket_operation([&] { return ::getsockopt(fd, level, option, value, &n); });
    if (result == 0)
    {
        *size = static_cast<int>(n);
        if (level == SOL_SOCKET && option == SO_ERROR && n == sizeof(int))
        {
            int error;
            std::memcpy(&error, value, n);
            if (error)
            {
                error = socket_error(error);
                std::memcpy(value, &error, n);
            }
        }
    }
    return result;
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

bool decode_address(const uint8_t* address, int length, sockaddr_storage& storage)
{
    if (!address || length < 2 || static_cast<size_t>(length) > sizeof(storage))
    {
        platform::RtSys::set_last_win32_error(10014);
        return false;
    }
    std::memcpy(&storage, address, length);
#ifndef LEANCLR_PLATFORM_WIN
    if (storage.ss_family == 23)
        storage.ss_family = AF_INET6;
    else if (storage.ss_family != 2)
    {
        platform::RtSys::set_last_win32_error(10047);
        return false;
    }
#endif
    return true;
}

template <bool Connect>
int address_operation(intptr_t fd, const uint8_t* address, int length)
{
    sockaddr_storage storage{};
    if (!decode_address(address, length, storage))
        return -1;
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

bool encode_address(sockaddr_storage& storage, int size, uint8_t* address, int* length)
{
    if (size > *length)
    {
        platform::RtSys::set_last_win32_error(10014);
        return false;
    }
#ifndef LEANCLR_PLATFORM_WIN
    if (storage.ss_family == AF_INET6)
        storage.ss_family = 23;
#endif
    std::memcpy(address, &storage, size);
    *length = size;
    return true;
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
            {
#if defined(__linux__)
                return platform::socket_async::accept_sync(fd, addr, &size);
#else
                return static_cast<intptr_t>(::accept(fd, addr, &size));
#endif
            }
            if constexpr (Kind == 1)
                return ::getsockname(fd, addr, &size);
            return ::getpeername(fd, addr, &size);
        });
    if (result != -1 && !encode_address(storage, size, address, length))
    {
        if constexpr (Kind == 0)
        {
            close_socket(result);
            platform::RtSys::set_last_win32_error(10014);
        }
        return -1;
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

int send_to(intptr_t fd, const char* data, int length, int flags, const uint8_t* address, int address_length)
{
    sockaddr_storage storage{};
    if (length < 0 || (flags & ~7))
    {
        platform::RtSys::set_last_win32_error(10022);
        return -1;
    }
    if (!decode_address(address, address_length, storage))
        return -1;
#ifndef LEANCLR_PLATFORM_WIN
    flags |= MSG_NOSIGNAL;
#endif
    return static_cast<int>(socket_operation([&] { return ::sendto(fd, data, length, flags, reinterpret_cast<sockaddr*>(&storage), address_length); }));
}

int receive_from(intptr_t fd, char* data, int length, int flags, uint8_t* address, int* address_length)
{
    if (length < 0 || (flags & ~7))
    {
        platform::RtSys::set_last_win32_error(10022);
        return -1;
    }
    if (!address || !address_length || *address_length < 2)
    {
        platform::RtSys::set_last_win32_error(10014);
        return -1;
    }
    sockaddr_storage storage{};
#ifdef LEANCLR_PLATFORM_WIN
    int size = sizeof(storage);
#else
    socklen_t size = sizeof(storage);
    flags |= MSG_TRUNC;
#endif
    auto count = socket_operation([&] { return ::recvfrom(fd, data, length, flags, reinterpret_cast<sockaddr*>(&storage), &size); });
    if (count < 0 || !encode_address(storage, size, address, address_length))
        return -1;
    if (count > length)
    {
        platform::RtSys::set_last_win32_error(10040);
        return -1;
    }
    return static_cast<int>(count);
}

#ifdef LEANCLR_PLATFORM_WIN
uint32_t nt_status_error(int status)
{
    return ::RtlNtStatusToDosError(status);
}

int completion_modes(intptr_t fd, int flags)
{
    return ::SetFileCompletionNotificationModes(reinterpret_cast<HANDLE>(fd), static_cast<UCHAR>(flags));
}

int receive_async(intptr_t fd, WSABUF* buffers, uint32_t count, DWORD* bytes, DWORD* flags, OVERLAPPED* overlapped, LPWSAOVERLAPPED_COMPLETION_ROUTINE callback)
{
    return ::WSARecv(fd, buffers, count, bytes, flags, overlapped, callback);
}

int send_async(intptr_t fd, WSABUF* buffers, uint32_t count, DWORD* bytes, DWORD flags, OVERLAPPED* overlapped, LPWSAOVERLAPPED_COMPLETION_ROUTINE callback)
{
    return ::WSASend(fd, buffers, count, bytes, flags, overlapped, callback);
}

int cancel_io(intptr_t fd, OVERLAPPED* overlapped)
{
    return ::CancelIoEx(reinterpret_cast<HANDLE>(fd), overlapped);
}

int overlapped_result(intptr_t fd, OVERLAPPED* overlapped, DWORD* bytes, int wait, DWORD* flags)
{
    return ::WSAGetOverlappedResult(fd, overlapped, bytes, wait, flags);
}
#endif

// These are the three unmanaged calli shapes used by the fixed System.Net.Sockets
// CoreLib companion for AcceptEx, GetAcceptExSockaddrs and ConnectEx.
constexpr metadata::RtCalliAbiType pointer_shape{15, sizeof(void*), alignof(void*), nullptr, 0};
constexpr metadata::RtCalliAbiType integer_shape{8, sizeof(int32_t), alignof(int32_t), nullptr, 0};
constexpr metadata::RtCalliAbiType void_shape{1, 0, 1, nullptr, 0};

template <typename T>
constexpr const metadata::RtCalliAbiType* socket_shape()
{
    static_assert(std::is_same_v<T, void*> || std::is_same_v<T, int> || std::is_void_v<T>);
    if constexpr (std::is_void_v<T>)
        return &void_shape;
    if constexpr (std::is_pointer_v<T>)
        return &pointer_shape;
    return &integer_shape;
}

template <typename R, typename... A>
struct ExtensionBridge
{
    using Fn = R(LEANCLR_PINVOKE_CALL_CDECL*)(A...);
    static constexpr const metadata::RtCalliAbiType* parameters[] = {socket_shape<A>()...};

    template <size_t... I>
    static void call(Fn fn, interp::RtStackObject* args, interp::RtStackObject* ret, std::index_sequence<I...>)
    {
        if constexpr (std::is_void_v<R>)
            fn(interp::EvalStackOp::get_param<A>(args, I)...);
        else
            interp::EvalStackOp::set_return(ret, fn(interp::EvalStackOp::get_param<A>(args, I)...));
    }

    static void invoke(void* target, interp::RtStackObject* args, interp::RtStackObject* ret)
    {
        call(reinterpret_cast<Fn>(target), args, ret, std::index_sequence_for<A...>{});
    }

    static constexpr metadata::RtCalliBridge descriptor(const char* name)
    {
        return {1, socket_shape<R>(), parameters, sizeof...(A), invoke, name};
    }
};

#if defined(__linux__)
int accept_extension(void* listener, void* target, void* buffer, int data_size, int local_size, int peer_size, void* bytes, void* overlapped)
{
    if (data_size)
    {
        platform::RtSys::set_last_win32_error(10045);
        return 0;
    }
    return platform::socket_async::accept(reinterpret_cast<intptr_t>(listener), reinterpret_cast<intptr_t>(target), buffer, local_size, peer_size,
                                          static_cast<unsigned*>(bytes), static_cast<uintptr_t*>(overlapped)) == 0;
}

void accept_addresses(void* buffer, int data_size, int local_size, int, void* local, void* local_length, void* peer, void* peer_length)
{
    auto* first = static_cast<uint8_t*>(buffer) + data_size;
    auto* second = first + local_size;
    *static_cast<void**>(local) = first + 16;
    *static_cast<void**>(peer) = second + 16;
    std::memcpy(local_length, first, sizeof(int));
    std::memcpy(peer_length, second, sizeof(int));
}

int connect_extension(void* socket, void* address, int size, void*, int data_size, void* bytes, void* overlapped)
{
    if (data_size)
    {
        platform::RtSys::set_last_win32_error(10045);
        return 0;
    }
    sockaddr_storage native{};
    if (!decode_address(static_cast<const uint8_t*>(address), size, native))
        return 0;
    return platform::socket_async::connect(reinterpret_cast<intptr_t>(socket), &native, size, static_cast<unsigned*>(bytes),
                                           static_cast<uintptr_t*>(overlapped)) == 0;
}

int find_extension(const interp::RtStackObject* args)
{
    using Op = interp::EvalStackOp;
    static constexpr uint8_t accept_id[] = {0xf1, 0x7d, 0x36, 0xb5, 0xac, 0xcb, 0xcf, 0x11, 0x95, 0xca, 0, 0x80, 0x5f, 0x48, 0xa1, 0x92};
    static constexpr uint8_t addresses_id[] = {0xf2, 0x7d, 0x36, 0xb5, 0xac, 0xcb, 0xcf, 0x11, 0x95, 0xca, 0, 0x80, 0x5f, 0x48, 0xa1, 0x92};
    static constexpr uint8_t connect_id[] = {0xb9, 0x07, 0xa2, 0x25, 0xf3, 0xdd, 0x60, 0x46, 0x8e, 0xe9, 0x76, 0xe5, 0x8c, 0x74, 0x06, 0x3e};
    auto id = Op::get_param<const void*>(args, 2);
    auto output = Op::get_param<void**>(args, 4);
    auto written = Op::get_param<unsigned*>(args, 6);
    if (Op::get_param<uint32_t>(args, 1) != 0xc8000006u || !id || Op::get_param<unsigned>(args, 3) != 16 || !output ||
        Op::get_param<unsigned>(args, 5) != sizeof(void*) || !written || Op::get_param<void*>(args, 7) || Op::get_param<void*>(args, 8))
    {
        platform::RtSys::set_last_win32_error(10022);
        return -1;
    }
    if (!std::memcmp(id, accept_id, 16))
        *output = reinterpret_cast<void*>(accept_extension);
    else if (!std::memcmp(id, addresses_id, 16))
        *output = reinterpret_cast<void*>(accept_addresses);
    else if (!std::memcmp(id, connect_id, 16))
        *output = reinterpret_cast<void*>(connect_extension);
    else
    {
        platform::RtSys::set_last_win32_error(10045);
        return -1;
    }
    *written = sizeof(void*);
    return 0;
}
#endif

RtResultVoid extension_ioctl(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const interp::RtStackObject* args,
                             interp::RtStackObject* ret) noexcept
{
    using P = void*;
    static constexpr metadata::RtCalliBridge bridges[] = {ExtensionBridge<int, P, P, P, int, int, int, P, P>::descriptor("AcceptEx"),
                                                          ExtensionBridge<void, P, int, int, int, P, P, P, P>::descriptor("GetAcceptExSockaddrs"),
                                                          ExtensionBridge<int, P, P, int, P, int, P, P>::descriptor("ConnectEx")};
    RET_ERR_ON_FAIL(vm::Calli::register_native_bridges(bridges, 3));
    using Op = interp::EvalStackOp;
#ifdef LEANCLR_PLATFORM_WIN
    int result = ::WSAIoctl(Op::get_param<intptr_t>(args, 0), Op::get_param<uint32_t>(args, 1), Op::get_param<void*>(args, 2), Op::get_param<uint32_t>(args, 3),
                            Op::get_param<void*>(args, 4), Op::get_param<uint32_t>(args, 5), Op::get_param<DWORD*>(args, 6),
                            Op::get_param<OVERLAPPED*>(args, 7), Op::get_param<LPWSAOVERLAPPED_COMPLETION_ROUTINE>(args, 8));
#elif defined(__linux__)
    int result = find_extension(args);
#else
    int result = -1;
    platform::RtSys::set_last_win32_error(10045);
#endif
    Op::set_return(ret, result);
    RET_VOID_OK();
}

int host_name(char* name, int capacity)
{
    if (!name || capacity <= 0)
    {
        platform::RtSys::set_last_win32_error(10014);
        return -1;
    }
    return socket_operation([&] { return ::gethostname(name, capacity); });
}

#ifdef LEANCLR_PLATFORM_WIN
using ResolverEntry = ADDRINFOW;
#else
struct ResolverEntry
{
    int flags, family, type, protocol;
    size_t length;
    Utf16Char* canonical;
    uint8_t* address;
    ResolverEntry* next;
};

int resolver_error(int error)
{
    switch (error)
    {
    case 0:
        return 0;
    case EAI_AGAIN:
        return 11002;
    case EAI_NONAME:
        return 11001;
    case EAI_MEMORY:
        return 8;
    case EAI_FAMILY:
        return 10047;
    case EAI_SYSTEM:
        return socket_error(errno);
    default:
        return 11003;
    }
}
#endif

void free_addresses(ResolverEntry* entry)
{
#ifdef LEANCLR_PLATFORM_WIN
    ::FreeAddrInfoW(entry);
#else
    while (entry)
    {
        auto* next = entry->next;
        std::free(entry);
        entry = next;
    }
#endif
}

int lookup(const Utf16Char* name, const Utf16Char* service, ResolverEntry* hints, ResolverEntry** results)
{
    if (!results || !name || !hints)
        return 10014;
    *results = nullptr;
#ifdef LEANCLR_PLATFORM_WIN
    int error;
    {
        vm::NativeWaitScope wait;
        error = ::GetAddrInfoW(reinterpret_cast<LPCWSTR>(name), reinterpret_cast<LPCWSTR>(service), hints, results);
    }
    platform::RtSys::set_last_win32_error(error);
    return error;
#else
    if (service || (hints->flags & ~2))
        return 10045;
    if (hints->family != 0 && hints->family != 2 && hints->family != 23)
        return 10047;
    utils::Utf8StringBuilder host(name);
    host.sure_null_terminator_but_not_append();
    addrinfo filter{};
    filter.ai_family = hints->family == 23 ? AF_INET6 : hints->family;
    filter.ai_socktype = SOCK_STREAM; // DNS returns each address once, independent of transport.
    filter.ai_flags = (hints->flags & 2) ? AI_CANONNAME : 0;
    addrinfo* head = nullptr;
    int error;
    {
        vm::NativeWaitScope wait;
        error = resolver_error(::getaddrinfo(host.get_const_chars(), nullptr, &filter, &head));
    }
    ResolverEntry** tail = results;
    for (auto* item = head; item && !error; item = item->ai_next)
    {
        if (item->ai_family != AF_INET && item->ai_family != AF_INET6)
            continue;
        utils::Utf16StringBuilder canonical;
        if (item->ai_canonname)
            canonical.append_utf8_str(item->ai_canonname);
        const size_t chars = canonical.length();
        auto* entry = static_cast<ResolverEntry*>(std::calloc(1, sizeof(ResolverEntry) + sizeof(sockaddr_storage) + (chars + 1) * sizeof(Utf16Char)));
        if (!entry)
        {
            error = 8;
            break;
        }
        entry->family = item->ai_family == AF_INET6 ? 23 : 2;
        entry->type = item->ai_socktype;
        entry->protocol = item->ai_protocol;
        entry->address = reinterpret_cast<uint8_t*>(entry + 1);
        entry->length = item->ai_addrlen;
        std::memcpy(entry->address, item->ai_addr, item->ai_addrlen);
        uint16_t family = static_cast<uint16_t>(entry->family);
        std::memcpy(entry->address, &family, sizeof(family));
        if (chars)
        {
            entry->canonical = reinterpret_cast<Utf16Char*>(entry->address + sizeof(sockaddr_storage));
            std::memcpy(entry->canonical, canonical.get_const_chars(), chars * sizeof(Utf16Char));
        }
        *tail = entry;
        tail = &entry->next;
    }
    if (head)
        ::freeaddrinfo(head);
    if (error)
    {
        free_addresses(*results);
        *results = nullptr;
    }
    platform::RtSys::set_last_win32_error(error);
    return error;
#endif
}

int reverse_lookup(const uint8_t* address, int length, Utf16Char* node, int capacity, Utf16Char* service, int service_capacity, int flags)
{
    sockaddr_storage storage{};
    if (!decode_address(address, length, storage))
        return platform::RtSys::get_last_win32_error();
    auto* addr = reinterpret_cast<sockaddr*>(&storage);
#ifdef LEANCLR_PLATFORM_WIN
    vm::NativeWaitScope wait;
    return ::GetNameInfoW(addr, length, reinterpret_cast<PWSTR>(node), capacity, reinterpret_cast<PWSTR>(service), service_capacity, flags);
#else
    if (!node || capacity <= 0 || service || service_capacity || (flags & ~4))
        return 10022;
    char host[NI_MAXHOST];
    {
        vm::NativeWaitScope wait;
        int error = resolver_error(::getnameinfo(addr, length, host, sizeof(host), nullptr, 0, flags ? NI_NAMEREQD : 0));
        if (error)
            return error;
    }
    utils::Utf16StringBuilder result;
    result.append_utf8_str(host);
    if (result.length() >= static_cast<size_t>(capacity))
        return 10014;
    std::memcpy(node, result.get_const_chars(), result.length() * sizeof(Utf16Char));
    node[result.length()] = 0;
    return 0;
#endif
}

} // namespace

void register_winsock()
{
#ifdef LEANCLR_PLATFORM_WIN
    vm::PInvokes::register_pinvoke("Interop/NtDll::RtlNtStatusToDosError", nullptr, NativeCall<nt_status_error>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<SetFileCompletionNotificationModes>g____PInvoke|3_0", nullptr,
                                   NativeCall<completion_modes>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSARecv>g____PInvoke|44_0", nullptr, NativeCall<receive_async>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSASend>g____PInvoke|49_0", nullptr, NativeCall<send_async>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSAGetOverlappedResult>g____PInvoke|41_0", nullptr,
                                   NativeCall<overlapped_result>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<CancelIoEx>g____PInvoke|0_0", nullptr, NativeCall<cancel_io>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<CancelIoEx>g____PInvoke|1_0", nullptr, NativeCall<cancel_io>::run);
#elif defined(__linux__)
    vm::PInvokes::register_pinvoke("Interop/NtDll::RtlNtStatusToDosError", nullptr, NativeCall<platform::socket_async::dos_error>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<SetFileCompletionNotificationModes>g____PInvoke|3_0", nullptr,
                                   NativeCall<platform::socket_async::modes>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSARecv>g____PInvoke|44_0", nullptr, NativeCall<platform::socket_async::read>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSASend>g____PInvoke|49_0", nullptr, NativeCall<platform::socket_async::write>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Winsock::<WSAGetOverlappedResult>g____PInvoke|41_0", nullptr,
                                   NativeCall<platform::socket_async::result>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<CancelIoEx>g____PInvoke|0_0", nullptr,
                                   NativeCall<platform::socket_async::cancel>::run);
    vm::PInvokes::register_pinvoke("[System.Net.Sockets]Interop/Kernel32::<CancelIoEx>g____PInvoke|1_0", nullptr,
                                   NativeCall<platform::socket_async::cancel>::run);
#endif
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSAIoctl>g____PInvoke|42_0", nullptr, extension_ioctl);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getsockopt>g____PInvoke|6_0", nullptr, NativeCall<get_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getsockopt>g____PInvoke|7_0", nullptr, NativeCall<get_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<setsockopt>g____PInvoke|19_0", nullptr, NativeCall<set_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<setsockopt>g____PInvoke|20_0", nullptr, NativeCall<set_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<setsockopt>g____PInvoke|21_0", nullptr, NativeCall<set_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<setsockopt>g____PInvoke|22_0", nullptr, NativeCall<set_option>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<GetNameInfoW>g____PInvoke|3_0", nullptr, NativeCall<reverse_lookup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSASocketW>g____PInvoke|12_0", nullptr, NativeCall<create_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<closesocket>g____PInvoke|0_0", nullptr, NativeCall<close_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<GetAddrInfoW>g____PInvoke|4_0", nullptr, NativeCall<lookup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<FreeAddrInfoW>g____PInvoke|5_0", nullptr, NativeCall<free_addresses>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<gethostname>g____PInvoke|1_0", nullptr, NativeCall<host_name>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<sendto>g____PInvoke|18_0", nullptr, NativeCall<send_to>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<recvfrom>g____PInvoke|14_0", nullptr, NativeCall<receive_from>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<ioctlsocket>g____PInvoke|10_0", nullptr, NativeCall<ioctl_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<ioctlsocket>g____PInvoke|11_0", nullptr, NativeCall<ioctl_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<closesocket>g____PInvoke|3_0", nullptr, NativeCall<close_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<bind>g____PInvoke|1_0", nullptr, NativeCall<address_operation<false>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<listen>g____PInvoke|12_0", nullptr, NativeCall<listen_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getsockname>g____PInvoke|5_0", nullptr, NativeCall<local_name>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<getpeername>g____PInvoke|4_0", nullptr, NativeCall<peer_name>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<shutdown>g____PInvoke|26_0", nullptr, NativeCall<shutdown_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSAConnect>g____PInvoke|38_0", nullptr, NativeCall<connect_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<accept>g____PInvoke|0_0", nullptr, NativeCall<name_operation<0>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<send>g____PInvoke|17_0", nullptr, NativeCall<transfer<true>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<recv>g____PInvoke|13_0", nullptr, NativeCall<transfer<false>>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::WSAStartup", nullptr, NativeCall<startup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::WSACleanup", nullptr, NativeCall<cleanup>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSASocketW>g____PInvoke|54_0", nullptr, NativeCall<create_socket>::run);
    vm::PInvokes::register_pinvoke("Interop/Winsock::<WSASocketW>g____PInvoke|55_0", nullptr, NativeCall<create_socket>::run);
}
} // namespace leanclr::pinvokes
#endif
