#include "build_config.h"
#if !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#undef interface
#undef min
#undef max
#elif !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_POSIX
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <poll.h>
#endif

#include <list>
#include "gc/gc_roots.h"
#include "vm/rt_exception.h"
#include "vm/rt_thread.h"
#include "metadata/module_def.h"
#include "vm/class.h"
#include "vm/execution.h"
#include "vm/field.h"
#include "vm/object.h"
#include "vm/internal_calls.h"
#include "vm/rt_array.h"
#include "vm/runtime.h"
#include "vm/rt_string.h"

namespace leanclr::icalls
{
namespace
{
using interp::EvalStackOp;
using Stack = interp::RtStackObject;
enum class Op
{
    Open,
    Close,
    Bind,
    Listen,
    Connect,
    Accept,
    Local,
    Remote,
    Send,
    Receive,
    Shutdown,
    Blocking,
    Available,
    Reuse
};

#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)

#if LEANCLR_PLATFORM_WIN
using Socket = SOCKET;
using Length = int;
static constexpr Socket invalid = INVALID_SOCKET;

static int error()
{
    return WSAGetLastError();
}

static int close_socket(Socket s)
{
    return closesocket(s);
}
#else
using Socket = int;
using Length = socklen_t;
static constexpr Socket invalid = -1;

static int socket_error(int native_error)
{
    switch (native_error)
    {
    case EACCES:
        return 10013;
    case EINTR:
        return 10004;
    case EBADF:
    case ENOTSOCK:
        return 10038;
    case EINVAL:
        return 10022;
    case EWOULDBLOCK:
        return 10035;
    case EINPROGRESS:
        return 10036;
    case EALREADY:
        return 10037;
    case EAFNOSUPPORT:
        return 10047;
    case EPROTONOSUPPORT:
        return 10043;
    case EOPNOTSUPP:
        return 10045;
    case EADDRINUSE:
        return 10048;
    case EADDRNOTAVAIL:
        return 10049;
    case ENETUNREACH:
        return 10051;
    case ECONNABORTED:
        return 10053;
    case EPIPE:
    case ECONNRESET:
        return 10054;
    case ENOBUFS:
    case ENOMEM:
        return 10055;
    case EISCONN:
        return 10056;
    case ENOTCONN:
        return 10057;
    case ETIMEDOUT:
        return 10060;
    case ECONNREFUSED:
        return 10061;
    case EHOSTUNREACH:
        return 10065;
    default:
        return 10022;
    }
}

static int error()
{
    return socket_error(errno);
}

static int close_socket(Socket s)
{
    return close(s);
}
#endif

static int native_family(int family)
{
    return family == 2 ? AF_INET : family == 23 ? AF_INET6 : AF_UNSPEC;
}

static int runtime_family(int family)
{
    return family == AF_INET ? 2 : family == AF_INET6 ? 23 : 0;
}

static uint8_t* buffer(vm::RtArray* array)
{
    return vm::Array::get_array_data_start_as<uint8_t>(array);
}

static bool unpack(vm::RtObject* object, sockaddr_storage& address, Length& length)
{
    if (!object)
        return false;
    auto* field = vm::Class::get_field_for_name(object->klass, "m_Buffer", false);
    auto* size = vm::Class::get_field_for_name(object->klass, "m_Size", false);
    vm::RtArray* bytes = nullptr;
    int32_t count = 0;
    if (!field || !size || vm::Field::get_instance_value(field, object, &bytes).is_err() || vm::Field::get_instance_value(size, object, &count).is_err() ||
        !bytes || count < 8 || count > bytes->length)
        return false;
    const auto* data = buffer(bytes);
    const int family = native_family(data[0] | (data[1] << 8));
    if (family == AF_INET)
    {
        auto& a = reinterpret_cast<sockaddr_in&>(address);
        a.sin_family = AF_INET;
        std::memcpy(&a.sin_port, data + 2, 2);
        std::memcpy(&a.sin_addr, data + 4, 4);
        length = sizeof(a);
    }
    else if (family == AF_INET6 && count >= 28)
    {
        auto& a = reinterpret_cast<sockaddr_in6&>(address);
        a.sin6_family = AF_INET6;
        std::memcpy(&a.sin6_port, data + 2, 2);
        std::memcpy(&a.sin6_addr, data + 8, 16);
        for (unsigned i = 0; i < 4; ++i)
            a.sin6_scope_id |= uint32_t(data[24 + i]) << (i * 8);
        length = sizeof(a);
    }
    else
        return false;
    return true;
}

static RtResult<vm::RtObject*> pack(const metadata::RtClass* klass, const sockaddr_storage& address)
{
    const int32_t family = runtime_family(address.ss_family);
    if (!family)
        RET_ERR(RtErr::NotSupported);

    DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(vm::RtObject*, result, LEANCLR_NEWOBJ_INTERNAL(klass, "SocketAddress"));
    int32_t size = family == 2 ? 16 : 28;
    const auto* ctor = vm::Class::get_method_for_name(klass, ".ctor", 2, false);
    if (!ctor)
        RET_ERR(RtErr::NotSupported);
    const void* args[] = {&family, &size};
    RET_ERR_ON_FAIL(vm::Runtime::invoke_with_run_cctor(ctor, result, args));
    auto* field = vm::Class::get_field_for_name(klass, "m_Buffer", false);
    vm::RtArray* bytes = nullptr;
    if (!field)
        RET_ERR(RtErr::NotSupported);
    RET_ERR_ON_FAIL(vm::Field::get_instance_value(field, result, &bytes));
    auto* data = buffer(bytes);
    if (family == 2)
    {
        const auto& a = reinterpret_cast<const sockaddr_in&>(address);
        std::memcpy(data + 2, &a.sin_port, 2);
        std::memcpy(data + 4, &a.sin_addr, 4);
    }
    else
    {
        const auto& a = reinterpret_cast<const sockaddr_in6&>(address);
        std::memcpy(data + 2, &a.sin6_port, 2);
        std::memcpy(data + 8, &a.sin6_addr, 16);
        for (unsigned i = 0; i < 4; ++i)
            data[24 + i] = uint8_t(a.sin6_scope_id >> (i * 8));
    }
    RET_OK(result);
}
#endif
} // namespace

bool socket_host_ready();
static RtResultVoid io_remove(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack*, Stack*) noexcept;

template <Op op>
static RtResultVoid socket_call(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const Stack* args, Stack* ret) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    if constexpr (op == Op::Reuse)
    {
        ret->i32 = 0;
        RET_VOID_OK();
    }
    else if constexpr (op == Op::Open)
    {
        auto* err = EvalStackOp::get_param<int*>(args, 3);
        auto family = native_family(args[0].i32);
        auto type = args[1].i32;
        Socket s = invalid;
        *err = 10047;
        if (family != AF_UNSPEC && (type == 1 || type == 2) && socket_host_ready())
        {
            s = socket(family, type == 1 ? SOCK_STREAM : SOCK_DGRAM, args[2].i32);
            *err = s == invalid ? error() : 0;
#if defined(SO_NOSIGPIPE)
            if (s != invalid)
            {
                int one = 1;
                setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
            }
#endif
        }
        EvalStackOp::set_return(ret, static_cast<intptr_t>(s));
        RET_VOID_OK();
    }
    else
    {
        const auto s = static_cast<Socket>(EvalStackOp::get_param<intptr_t>(args, 0));
        constexpr int err_idx = op == Op::Close || op == Op::Available || op == Op::Accept ? 1 : op == Op::Send || op == Op::Receive ? 4 : 2;
        auto* err = EvalStackOp::get_param<int*>(args, err_idx);
        *err = 0;
        int status = 0;
        if constexpr (op == Op::Close)
        {
            if (close_socket(s) < 0)
                *err = error();
            return io_remove(nullptr, nullptr, args, ret);
        }
        else if constexpr (op == Op::Listen)
            status = listen(s, args[1].i32);
        else if constexpr (op == Op::Shutdown)
            status = shutdown(s, args[1].i32);
        else if constexpr (op == Op::Available || op == Op::Blocking)
        {
#if LEANCLR_PLATFORM_WIN
            u_long value = op == Op::Blocking && !args[1].i32;
            status = ioctlsocket(s, op == Op::Blocking ? FIONBIO : FIONREAD, &value);
#else
            int value = op == Op::Blocking && !args[1].i32;
            status = ioctl(s, op == Op::Blocking ? FIONBIO : FIONREAD, &value);
#endif
            if constexpr (op == Op::Available)
                ret->i32 = status < 0 ? 0 : static_cast<int32_t>(value);
        }
        else if constexpr (op == Op::Bind || op == Op::Connect)
        {
            sockaddr_storage address{};
            Length length{};
            if (!unpack(args[1].obj, address, length))
            {
                *err = 10022;
                RET_VOID_OK();
            }
            if constexpr (op == Op::Bind)
                status = bind(s, reinterpret_cast<sockaddr*>(&address), length);
            else
            {
                int failure = 0;
                {
                    vm::NativeScope unlocked;
                    status = connect(s, reinterpret_cast<sockaddr*>(&address), length);
                    if (status < 0)
                        failure = error();
                }
                *err = failure;
                RET_VOID_OK();
            }
        }
        else if constexpr (op == Op::Accept)
        {
            Socket child;
            int failure = 0;
            {
                vm::NativeScope unlocked;
                child = accept(s, nullptr, nullptr);
                if (child == invalid)
                    failure = error();
            }
            *err = failure;
            EvalStackOp::set_return(ret, static_cast<intptr_t>(child));
            RET_VOID_OK();
        }
        else if constexpr (op == Op::Local || op == Op::Remote)
        {
            sockaddr_storage addr{};
            Length n = sizeof(addr);
            auto* p = reinterpret_cast<sockaddr*>(&addr);
            status = op == Op::Local ? getsockname(s, p, &n) : getpeername(s, p, &n);
            ret->obj = nullptr;
            if (!status)
            {
                DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass, vm::Class::get_class_from_typesig(method->return_type));
                UNWRAP_OR_RET_ERR_ON_FAIL(ret->obj, pack(klass, addr));
            }
        }
        else if constexpr (op == Op::Send || op == Op::Receive)
        {
            // Mono passes a pinned unmanaged buffer and holds the SafeSocketHandle.
            // Keep execution held while touching managed argument slots and capture
            // OS error before re-entering execution.
            const auto len = args[2].i32;
            auto* bytes = static_cast<char*>(args[1].ptr);
            const auto managed_flags = args[3].i32;
            if (len < 0 || (!bytes && len) || (managed_flags & ~7))
            {
                *err = 10022;
                ret->i32 = 0;
                RET_VOID_OK();
            }
            int flags = managed_flags;
#ifdef MSG_NOSIGNAL
            if constexpr (op == Op::Send)
                flags |= MSG_NOSIGNAL;
#endif
            int failure = 0;
            {
                vm::NativeScope unlocked;
                status = op == Op::Send ? static_cast<int>(send(s, bytes, len, flags)) : static_cast<int>(recv(s, bytes, len, flags));
                if (status < 0)
                    failure = error();
            }
            *err = failure;
            ret->i32 = status < 0 ? 0 : status;
            RET_VOID_OK();
        }
        if (status < 0)
            *err = error();
        RET_VOID_OK();
    }
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

// Socket only needs to know whether the address family is usable. Avoid
// depending on the BCL's platform-specific interface enumeration for this.
static RtResultVoid protocol_supported(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack* ret) noexcept
{
    const int32_t component = args[0].i32;
    ret->i32 = 0;
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    int family = component == 0 ? AF_INET : component == 1 ? AF_INET6 : AF_UNSPEC;
    if (family != AF_UNSPEC && socket_host_ready())
    {
        Socket s = socket(family, SOCK_DGRAM, 0);
        if (s != invalid)
        {
            close_socket(s);
            ret->i32 = 1;
        }
    }
#endif
    RET_VOID_OK();
}

#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
static bool map_integer_option(int& level, int& option)
{
    if (level == 65535)
    {
        level = SOL_SOCKET;
        switch (option)
        {
        case 4:
            option = SO_REUSEADDR;
            return true;
        case 8:
            option = SO_KEEPALIVE;
            return true;
        case 32:
            option = SO_BROADCAST;
            return true;
        case 4097:
            option = SO_SNDBUF;
            return true;
        case 4098:
            option = SO_RCVBUF;
            return true;
        case 4099:
            option = SO_SNDLOWAT;
            return true;
        case 4100:
            option = SO_RCVLOWAT;
            return true;
        case 4101:
            option = SO_SNDTIMEO;
            return true;
        case 4102:
            option = SO_RCVTIMEO;
            return true;
        case 4103:
            option = SO_ERROR;
            return true;
        default:
            return false;
        }
    }
    if (level == 6 && option == 1)
    {
        level = IPPROTO_TCP;
        option = TCP_NODELAY;
        return true;
    }
    if (level == 41 && option == 27)
    {
        level = IPPROTO_IPV6;
        option = IPV6_V6ONLY;
        return true;
    }
    if (level == 0 && option == 14)
    {
        level = IPPROTO_IP;
#if defined(IP_MTU_DISCOVER)
        option = IP_MTU_DISCOVER;
        return true;
#elif defined(IP_DONTFRAGMENT)
        option = IP_DONTFRAGMENT;
        return true;
#endif
    }
    return false;
}
#endif

static RtResultVoid set_option(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack*) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    auto* err = EvalStackOp::get_param<int32_t*>(args, 6);
    *err = 10042;
    if (args[3].obj || args[4].obj)
        RET_VOID_OK();
    int level = args[1].i32, option = args[2].i32, value = args[5].i32;
    if (!map_integer_option(level, option) || (level == SOL_SOCKET && option == SO_ERROR))
        RET_VOID_OK();
#if defined(IP_MTU_DISCOVER)
    if (level == IPPROTO_IP && option == IP_MTU_DISCOVER)
        value = value ? IP_PMTUDISC_DO : IP_PMTUDISC_DONT;
#endif
    const auto s = static_cast<Socket>(EvalStackOp::get_param<intptr_t>(args, 0));
    const char* data = reinterpret_cast<const char*>(&value);
    Length len = sizeof(value);
#if LEANCLR_PLATFORM_POSIX
    timeval tv{};
    if (level == SOL_SOCKET && (option == SO_RCVTIMEO || option == SO_SNDTIMEO))
    {
        tv.tv_sec = value / 1000;
        tv.tv_usec = (value % 1000) * 1000;
        data = reinterpret_cast<const char*>(&tv);
        len = sizeof(tv);
    }
#endif
    *err = setsockopt(s, level, option, data, len) == 0 ? 0 : error();
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}
// IOSelectorJob and its callback are kept alive across the wait. All job
// state is accessed with exclusive execution. poll receives only a native
// snapshot so close and cancellation can proceed while it is blocked.
namespace
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
#if LEANCLR_PLATFORM_WIN
using PollFd = WSAPOLLFD;

static int poll_socket(PollFd* entries, size_t count, int ms)
{
    return WSAPoll(entries, static_cast<ULONG>(count), ms);
}
#else
using PollFd = pollfd;

static int poll_socket(PollFd* entries, size_t count, int ms)
{
    return poll(entries, count, ms);
}
#endif
struct Job
{
    uint64_t id;
    Socket socket;
    short interest;
    vm::RtObject* object;
};

std::list<Job> jobs;
std::condition_variable_any io_changed;
bool io_running = false;
bool io_stop = false;
bool io_dispatching = false;
uint64_t next_job = 0;
const metadata::RtMethodInfo* queue_job = nullptr;

static RtResultVoid complete_job(Job& job, bool disposed)
{
    if (disposed)
    {
        const auto* mark = vm::Class::get_method_for_name(job.object->klass, "MarkDisposed", 0, false);
        if (!mark)
            RET_ERR(RtErr::NotSupported);
        RET_ERR_ON_FAIL(vm::Runtime::invoke_with_run_cctor(mark, job.object, nullptr));
    }
    else
    {
        Stack args[2]{};
        args[0].obj = job.object;
        args[1].i32 = 1;
        RET_ERR_ON_FAIL(vm::Runtime::invoke_stackobject_arguments_with_run_cctor(queue_job, args, nullptr));
    }
    RET_VOID_OK();
}

} // namespace

void run_io_worker(void*)
{
    auto* thread = vm::Thread::attach_current_thread(nullptr);
    std::vector<PollFd> descriptors;
    std::vector<uint64_t> ids;
    while (true)
    {
        if (!io_changed.wait_for(vm::execution, std::chrono::seconds(30), [] { return io_stop || !jobs.empty(); }) || io_stop)
            break;
        descriptors.clear();
        ids.clear();
        for (auto& job : jobs)
        {
            descriptors.push_back({job.socket, job.interest, 0});
            ids.push_back(job.id);
        }
        int ready;
        {
            vm::NativeScope release;
            ready = poll_socket(descriptors.data(), descriptors.size(), 10);
        }
        if (ready <= 0)
            continue;
        std::list<Job> completed;
        size_t cursor = 0;
        for (auto it = jobs.begin(); it != jobs.end();)
        {
            while (cursor < ids.size() && ids[cursor] < it->id)
                ++cursor;
            auto current = it++;
            if (cursor < ids.size() && ids[cursor] == current->id && descriptors[cursor].revents)
                completed.splice(completed.end(), jobs, current);
        }
        io_dispatching = true;
        for (auto& job : completed)
        {
            if (complete_job(job, false).is_err())
            {
                auto* ex = vm::Exception::get_and_clear_current_exception();
                if (ex)
                    (void)vm::Exception::report_unhandled_exception(ex);
                if (complete_job(job, true).is_err())
                    (void)vm::Exception::get_and_clear_current_exception();
            }
            gc::GcRoots::unregister_slot(&job.object);
        }
        io_dispatching = false;
    }
    io_running = false;
    io_changed.notify_all();
    vm::Thread::detach(thread);
}
#else
} // namespace

void run_io_worker(void*)
{
}
#endif

bool io_selector_idle()
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    return jobs.empty() && !io_dispatching;
#else
    return true;
#endif
}

void stop_io_selector()
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    io_stop = true;
    io_changed.notify_all();
    io_changed.wait(vm::execution, [] { return !io_running; });
#endif
}

unsigned io_selector_workers()
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    return io_running ? 1 : 0;
#else
    return 0;
#endif
}

static RtResultVoid io_add(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* p, Stack*) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    if (io_stop || vm::services_stopping)
        RET_ERR(RtErr::InvalidOperation);
    auto* obj = p[1].obj;
    if (!obj)
        RET_ERR(RtErr::ArgumentNull);
    const auto* field = vm::Class::get_field_for_name(obj->klass, "operation", false);
    int32_t operation = 0;
    if (!field)
        RET_ERR(RtErr::NotSupported);
    RET_ERR_ON_FAIL(vm::Field::get_instance_value(field, obj, &operation));
    if (operation != 1 && operation != 2)
        RET_ERR(RtErr::Argument);
    if (!queue_job)
    {
        DECLARING_AND_UNWRAP_OR_RET_ERR_ON_FAIL(metadata::RtClass*, klass,
                                                metadata::RtModuleDef::get_corlib_module()->get_class_by_name("System.Threading.ThreadPool", false, true));
        RET_ERR_ON_FAIL(vm::Class::initialize_methods(klass));
        queue_job = vm::Class::get_method_for_name(klass, "UnsafeQueueCustomWorkItem", 2, false);
        if (!queue_job)
            RET_ERR(RtErr::NotSupported);
    }
    if (!io_running)
    {
        if (!vm::start_io_selector_worker())
            RET_ERR(RtErr::NotSupported);
        io_running = true;
    }
    jobs.push_back({++next_job, static_cast<Socket>(EvalStackOp::get_param<intptr_t>(p, 0)), static_cast<short>(operation == 1 ? POLLIN : POLLOUT), obj});
    gc::GcRoots::register_slot(&jobs.back().object);
    io_changed.notify_one();
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

static RtResultVoid io_remove(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* p, Stack*) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    const auto handle = static_cast<Socket>(EvalStackOp::get_param<intptr_t>(p, 0));
    std::list<Job> removed;
    for (auto it = jobs.begin(); it != jobs.end();)
    {
        auto current = it++;
        if (current->socket == handle)
            removed.splice(removed.end(), jobs, current);
    }
    RtErr outcome = RtErr::None;
    for (auto& job : removed)
    {
        auto result = complete_job(job, true);
        if (result.is_err())
            outcome = result.unwrap_err();
        gc::GcRoots::unregister_slot(&job.object);
    }
    return outcome;
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

static RtResultVoid poll_invoker(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack* ret) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    const auto timeout = args[2].i32;
    const auto mode = args[1].i32;
    auto* err = EvalStackOp::get_param<int32_t*>(args, 3);
    const auto handle = EvalStackOp::get_param<intptr_t>(args, 0);
    ret->i32 = 0;
    if (mode < 0 || mode > 2 || timeout < -1)
    {
        *err = 10022;
        RET_VOID_OK();
    }
    const auto s = static_cast<Socket>(handle);
#if LEANCLR_PLATFORM_POSIX
    // poll has no FD_SETSIZE limit on POSIX.
    const short events = mode == 0 ? POLLIN : mode == 1 ? POLLOUT : POLLPRI;
    PollFd descriptor{s, events, 0};
#else
    fd_set ready{};
    FD_SET(s, &ready);
    timeval interval{timeout / 1000000, timeout % 1000000};
#endif
    int count, failure = 0;
    {
        vm::NativeScope release;
#if LEANCLR_PLATFORM_POSIX
        count = poll_socket(&descriptor, 1, timeout < 0 ? -1 : static_cast<int>((int64_t(timeout) + 999) / 1000));
#else
        count = select(0, mode == 0 ? &ready : nullptr, mode == 1 ? &ready : nullptr, mode == 2 ? &ready : nullptr, timeout < 0 ? nullptr : &interval);
#endif
        if (count < 0)
            failure = error();
    }
#if LEANCLR_PLATFORM_POSIX
    if (descriptor.revents & POLLNVAL)
        failure = 10038;
    if (!failure)
        ret->i32 = (descriptor.revents & (events | (mode == 2 ? POLLERR : POLLERR | POLLHUP))) != 0;
#else
    ret->i32 = count > 0;
#endif
    *err = failure;
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

static RtResultVoid get_option(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack*) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    auto** val = EvalStackOp::get_param<vm::RtObject**>(args, 3);
    auto* err = EvalStackOp::get_param<int32_t*>(args, 4);
    *val = nullptr;
    *err = 10042;
    int level = args[1].i32, option = args[2].i32;
    if (!map_integer_option(level, option))
        RET_VOID_OK();
    int value = 0;
    Length length = sizeof(value);
    char* data = reinterpret_cast<char*>(&value);
#if LEANCLR_PLATFORM_POSIX
    timeval tv{};
    const bool is_timeout = level == SOL_SOCKET && (option == SO_RCVTIMEO || option == SO_SNDTIMEO);
    if (is_timeout)
    {
        data = reinterpret_cast<char*>(&tv);
        length = sizeof(tv);
    }
#endif
    const auto s = static_cast<Socket>(EvalStackOp::get_param<intptr_t>(args, 0));
    *err = getsockopt(s, level, option, data, &length) == 0 ? 0 : error();
    if (!*err)
    {
#if LEANCLR_PLATFORM_POSIX
        if (is_timeout)
        {
            const int64_t msec = tv.tv_sec > INT32_MAX / 1000 ? INT32_MAX : static_cast<int64_t>(tv.tv_sec) * 1000 + (tv.tv_usec + 999) / 1000;
            value = static_cast<int>(msec > INT32_MAX ? INT32_MAX : msec);
        }
        else if (level == SOL_SOCKET && option == SO_ERROR && value)
        {
            value = socket_error(value);
        }
#endif
#if defined(IP_MTU_DISCOVER)
        if (level == IPPROTO_IP && option == IP_MTU_DISCOVER)
            value = value == IP_PMTUDISC_DO || value == IP_PMTUDISC_PROBE;
#endif
        UNWRAP_OR_RET_ERR_ON_FAIL(*val, LEANCLR_BOX_OBJECT_INTERNAL(vm::Class::get_corlib_types().cls_int32, &value, "SocketOption"));
    }
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

#if !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_WIN
static RtResultVoid win32_error_message(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack* ret) noexcept
{
    wchar_t message[512]{};
    auto count = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, static_cast<DWORD>(args[0].i32), 0, message,
                                static_cast<DWORD>(std::size(message)), nullptr);
    while (count && (message[count - 1] == L'\r' || message[count - 1] == L'\n'))
        --count;
    ret->obj = count ? vm::String::create_string_from_utf16chars(reinterpret_cast<const Utf16Char*>(message), static_cast<int32_t>(count))
                     : vm::String::create_string_from_utf8cstr("Unknown system error");
    RET_VOID_OK();
}
#endif
template <bool Receiving>
static RtResultVoid datagram(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo*, const Stack* args, Stack* ret) noexcept
{
#if !LEANCLR_PLATFORM_PORTABLE && (LEANCLR_PLATFORM_WIN || LEANCLR_PLATFORM_POSIX)
    const auto handle = static_cast<Socket>(EvalStackOp::get_param<intptr_t>(args, 0));
    char* data = static_cast<char*>(args[1].ptr);
    int count = args[2].i32, flags = args[3].i32;
    auto** result = Receiving ? EvalStackOp::get_param<vm::RtObject**>(args, 4) : nullptr;
    auto* endpoint = Receiving ? *result : args[4].obj;
    auto* err = EvalStackOp::get_param<int32_t*>(args, 5);
    sockaddr_storage address{};
    Length size = sizeof(address);
    if (count < 0 || (!data && count) || (flags & ~7) || !endpoint || (!Receiving && !unpack(endpoint, address, size)))
    {
        *err = 10022;
        ret->i32 = 0;
        RET_VOID_OK();
    }
    int status, failure = 0;
    {
        vm::NativeScope release;
        if constexpr (Receiving)
            status = static_cast<int>(recvfrom(handle, data, count, flags, reinterpret_cast<sockaddr*>(&address), &size));
        else
            status = static_cast<int>(sendto(handle, data, count, flags, reinterpret_cast<const sockaddr*>(&address), size));
        if (status < 0)
            failure = error();
    }
    *err = failure;
    if constexpr (Receiving)
        if (!failure)
            UNWRAP_OR_RET_ERR_ON_FAIL(*result, pack(endpoint->klass, address));
    ret->i32 = status < 0 ? 0 : status;
    RET_VOID_OK();
#else
    RET_ERR(RtErr::NotSupported);
#endif
}

utils::Span<vm::InternalCallEntry> socket_internal_calls()
{
    static vm::InternalCallEntry entries[] = {
        {"System.Net.Sockets.Socket::SendTo_icall(System.IntPtr,System.Byte*,System.Int32,System.Net.Sockets.SocketFlags,System.Net.SocketAddress,System.Int32&"
         ",System.Boolean)",
         nullptr, datagram<false>},
        {"System.Net.Sockets.Socket::ReceiveFrom_icall(System.IntPtr,System.Byte*,System.Int32,System.Net.Sockets.SocketFlags,System.Net.SocketAddress&,System."
         "Int32&,System.Boolean)",
         nullptr, datagram<true>},
#if !LEANCLR_PLATFORM_PORTABLE && LEANCLR_PLATFORM_WIN
        {"System.ComponentModel.Win32Exception::GetErrorMessage(System.Int32)", nullptr, win32_error_message},
#endif
        {"System.Net.Sockets.Socket::Poll_icall(System.IntPtr,System.Net.Sockets.SelectMode,System.Int32,System.Int32&)", nullptr, poll_invoker},
        {"System.Net.Sockets.Socket::GetSocketOption_obj_icall(System.IntPtr,System.Net.Sockets.SocketOptionLevel,System.Net.Sockets.SocketOptionName,System."
         "Object&,System.Int32&)",
         nullptr, get_option},
        {"System.IOSelector::Add(System.IntPtr,System.IOSelectorJob)", nullptr, io_add},
        {"System.IOSelector::Remove(System.IntPtr)", nullptr, io_remove},
        {"System.Net.Sockets.Socket::SetSocketOption_icall(System.IntPtr,System.Net.Sockets.SocketOptionLevel,System.Net.Sockets.SocketOptionName,System."
         "Object,System.Byte[],System.Int32,System.Int32&)",
         nullptr, set_option},
        {"System.Net.Sockets.Socket::IsProtocolSupported(System.Net.NetworkInformation.NetworkInterfaceComponent)", nullptr, protocol_supported},
        {"System.Net.Sockets.Socket::Socket_icall(System.Net.Sockets.AddressFamily,System.Net.Sockets.SocketType,System.Net.Sockets.ProtocolType,System.Int32&"
         ")",
         nullptr, socket_call<Op::Open>},
        {"System.Net.Sockets.Socket::Available_icall(System.IntPtr,System.Int32&)", nullptr, socket_call<Op::Available>},
        {"System.Net.Sockets.Socket::LocalEndPoint_icall(System.IntPtr,System.Int32,System.Int32&)", nullptr, socket_call<Op::Local>},
        {"System.Net.Sockets.Socket::Blocking_icall(System.IntPtr,System.Boolean,System.Int32&)", nullptr, socket_call<Op::Blocking>},
        {"System.Net.Sockets.Socket::RemoteEndPoint_icall(System.IntPtr,System.Int32,System.Int32&)", nullptr, socket_call<Op::Remote>},
        {"System.Net.Sockets.Socket::Accept_icall(System.IntPtr,System.Int32&,System.Boolean)", nullptr, socket_call<Op::Accept>},
        {"System.Net.Sockets.Socket::Bind_icall(System.IntPtr,System.Net.SocketAddress,System.Int32&)", nullptr, socket_call<Op::Bind>},
        {"System.Net.Sockets.Socket::Listen_icall(System.IntPtr,System.Int32,System.Int32&)", nullptr, socket_call<Op::Listen>},
        {"System.Net.Sockets.Socket::Connect_icall(System.IntPtr,System.Net.SocketAddress,System.Int32&,System.Boolean)", nullptr, socket_call<Op::Connect>},
        {"System.Net.Sockets.Socket::Receive_icall(System.IntPtr,System.Byte*,System.Int32,System.Net.Sockets.SocketFlags,System.Int32&,System.Boolean)",
         nullptr, socket_call<Op::Receive>},
        {"System.Net.Sockets.Socket::Send_icall(System.IntPtr,System.Byte*,System.Int32,System.Net.Sockets.SocketFlags,System.Int32&,System.Boolean)", nullptr,
         socket_call<Op::Send>},
        {"System.Net.Sockets.Socket::Close_icall(System.IntPtr,System.Int32&)", nullptr, socket_call<Op::Close>},
        {"System.Net.Sockets.Socket::Shutdown_icall(System.IntPtr,System.Net.Sockets.SocketShutdown,System.Int32&)", nullptr, socket_call<Op::Shutdown>},
        {"System.Net.Sockets.Socket::SupportsPortReuse(System.Net.Sockets.ProtocolType)", nullptr, socket_call<Op::Reuse>},
    };
    return {entries, std::size(entries)};
}
} // namespace leanclr::icalls
