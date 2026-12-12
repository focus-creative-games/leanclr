#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
#include "socket_async.h"
#include "kernel32.h"
#include "rt_sys.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <climits>
#include <vector>
#include <list>
#include <unordered_map>
#include <mutex>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

namespace leanclr::platform::socket_async
{
namespace
{
constexpr uint32_t pending_status = 0x103;
constexpr uint32_t canceled_status = 0xc0000120;

struct Binding
{
    intptr_t port;
    uintptr_t key;
    bool skip_success;
};

enum class Kind
{
    Read,
    Write,
    Accept,
    Connect
};

struct Operation
{
    uint64_t id;
    int fd;
    Kind kind;
    int flags;
    uintptr_t* overlapped;
    Binding binding;
    std::vector<iovec> buffers;
    int target = -1;
    uint8_t* addresses = nullptr;
    int local_size = 0;
    int peer_size = 0;
};

int failed(int error)
{
    RtSys::set_last_win32_error(error);
    return -1;
}

uint32_t socket_status(int error)
{
    switch (error)
    {
    case ECONNREFUSED:
        return 0xc0000236;
    case ENETUNREACH:
        return 0xc000023c;
    case EHOSTUNREACH:
        return 0xc000023d;
    case ECONNRESET:
    case EPIPE:
        return 0xc000020d;
    case ECONNABORTED:
        return 0xc0000241;
    case ENOTCONN:
        return 0xc000020c;
    case ETIMEDOUT:
        return 0xc00000b5;
    case EMSGSIZE:
        return 0x80000005;
    default:
        return 0xc0000001;
    }
}

// accept4 flags affect the accepted descriptor, not the blocking mode of the
// listener. Serialize the temporary flag change with sync accept and FIONBIO.
std::mutex mode_mutex;

template <class F>
int nonblocking_call(int fd, bool& blocking, F call)
{
    std::lock_guard<std::mutex> lock(mode_mutex);
    int flags = ::fcntl(fd, F_GETFL);
    if (flags < 0)
        return -1;
    blocking = !(flags & O_NONBLOCK);
    if (blocking && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0)
        return -1;
    int value = call();
    int error = errno;
    if (blocking)
        ::fcntl(fd, F_SETFL, flags);
    errno = error;
    return value;
}

bool store_address(uint8_t* buffer, int capacity, sockaddr_storage& addr, socklen_t size)
{
    if (capacity < 16 || size > static_cast<unsigned>(capacity - 16))
        return false;
    if (addr.ss_family == AF_INET6)
        addr.ss_family = 23;
    uint32_t length = size;
    std::memcpy(buffer, &length, sizeof(length));
    std::memcpy(buffer + 16, &addr, size);
    return true;
}

uint32_t accept_ready(Operation& op)
{
    sockaddr_storage peer{}, local{};
    socklen_t peer_size = sizeof(peer), local_size = sizeof(local);
    bool blocking;
    int accepted = nonblocking_call(op.fd, blocking, [&] { return ::accept4(op.fd, reinterpret_cast<sockaddr*>(&peer), &peer_size, SOCK_CLOEXEC); });
    if (accepted < 0)
        return errno == EAGAIN || errno == EINTR ? pending_status : socket_status(errno);
    uint32_t status = 0;
    if (::getsockname(accepted, reinterpret_cast<sockaddr*>(&local), &local_size) != 0)
        status = socket_status(errno);
    else if (!store_address(op.addresses, op.local_size, local, local_size) || !store_address(op.addresses + op.local_size, op.peer_size, peer, peer_size))
        status = 0x80000005;
    else if (::dup3(accepted, op.target, O_CLOEXEC) < 0)
        status = socket_status(errno);
    ::close(accepted);
    return status;
}

class Reactor
{
    std::mutex mutex;
    std::unordered_map<int, Binding> bindings;
    std::list<Operation> pending;
    uint64_t sequence = 0;
    int wake_fd = -1;
    pthread_t worker{};
    bool stopped = false;

    void wake()
    {
        if (wake_fd < 0)
            return;
        uint64_t one = 1;
        while (::write(wake_fd, &one, sizeof(one)) < 0 && errno == EINTR)
        {
        }
    }

    static void complete(Operation& op, uint32_t status, uint32_t bytes, bool notify)
    {
        op.overlapped[0] = status;
        op.overlapped[1] = bytes;
        if (notify)
            Kernel32::post_queued_completion_status(op.binding.port, bytes, op.binding.key, reinterpret_cast<intptr_t>(op.overlapped));
    }

    static uint32_t attempt(Operation& op, uint32_t& bytes)
    {
        if (op.kind == Kind::Accept)
            return accept_ready(op);
        if (op.kind == Kind::Connect)
        {
            int error = 0;
            socklen_t size = sizeof(error);
            if (::getsockopt(op.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0)
                error = errno;
            return error ? socket_status(error) : 0;
        }
        msghdr msg{};
        msg.msg_iov = op.buffers.data();
        msg.msg_iovlen = op.buffers.size();
        ssize_t n;
        do
        {
            n = op.kind == Kind::Write ? ::sendmsg(op.fd, &msg, op.flags | MSG_DONTWAIT | MSG_NOSIGNAL) : ::recvmsg(op.fd, &msg, op.flags | MSG_DONTWAIT);
        } while (n < 0 && errno == EINTR);
        if (n < 0)
            return errno == EAGAIN ? pending_status : socket_status(errno);
        bytes = static_cast<uint32_t>(n);
        return (msg.msg_flags & MSG_TRUNC) ? 0x80000005 : 0;
    }

    void run()
    {
        std::vector<pollfd> descriptors;
        std::vector<uint64_t> ids;
        std::unique_lock<std::mutex> lock(mutex);
        while (!stopped)
        {
            descriptors.clear();
            ids.clear();
            descriptors.push_back({wake_fd, POLLIN, 0});
            for (const auto& op : pending)
            {
                descriptors.push_back({op.fd, static_cast<short>(op.kind == Kind::Write || op.kind == Kind::Connect ? POLLOUT : POLLIN), 0});
                ids.push_back(op.id);
            }
            lock.unlock();
            int count;
            do
            {
                count = ::poll(descriptors.data(), descriptors.size(), -1);
            } while (count < 0 && errno == EINTR);
            lock.lock();
            if (count <= 0)
                continue;
            if (descriptors[0].revents)
            {
                uint64_t value;
                while (::read(wake_fd, &value, sizeof(value)) < 0 && errno == EINTR)
                {
                }
            }
            // The sequence number distinguishes a canceled operation from a new
            // operation even if both its fd and OVERLAPPED address were reused.
            auto it = pending.begin();
            for (size_t i = 0; i < ids.size() && it != pending.end(); ++i)
            {
                if (it->id != ids[i])
                    continue;
                auto current = it++;
                if (!descriptors[i + 1].revents)
                    continue;
                uint32_t bytes = 0;
                uint32_t status = attempt(*current, bytes);
                if (status != pending_status)
                {
                    complete(*current, status, bytes, true);
                    pending.erase(current);
                }
            }
        }
    }

    bool start()
    {
        if (wake_fd >= 0)
            return true;
        wake_fd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (wake_fd < 0)
            return false;
        if (::pthread_create(
                &worker, nullptr,
                [](void* ctx) -> void*
                {
                    static_cast<Reactor*>(ctx)->run();
                    return nullptr;
                },
                this) == 0)
            return true;
        ::close(wake_fd);
        wake_fd = -1;
        return false;
    }

    bool remove(int fd, uintptr_t* overlapped)
    {
        bool found = false;
        for (auto it = pending.begin(); it != pending.end();)
        {
            if ((fd == -1 || it->fd == fd || it->target == fd) && (!overlapped || it->overlapped == overlapped))
            {
                complete(*it, canceled_status, 0, true);
                it = pending.erase(it);
                found = true;
            }
            else
                ++it;
        }
        if (found)
            wake();
        return found;
    }

  public:
    ~Reactor()
    {
        stop();
    }

    bool bind(int fd, intptr_t port, uintptr_t key)
    {
        std::lock_guard<std::mutex> lock(mutex);
        int type;
        socklen_t length = sizeof(type);
        if (stopped || ::getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &length) != 0)
        {
            failed(6);
            return false;
        }
        if (!bindings.emplace(fd, Binding{port, key, false}).second)
        {
            failed(87);
            return false;
        }
        return true;
    }

    int modes(int fd, int flags)
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = bindings.find(fd);
        if (it == bindings.end() || (flags & ~3))
        {
            failed(87);
            return 0;
        }
        it->second.skip_success |= (flags & 1) != 0;
        return 1;
    }

    int submit(bool send, int fd, const Buffer* buffers, unsigned count, unsigned* transferred, unsigned flags, uintptr_t* ov, intptr_t callback)
    {
        if (!buffers || !count || !transferred || !ov)
            return failed(10014);
        if (callback || (flags & ~7) || count > IOV_MAX)
            return failed(10045);
        std::lock_guard<std::mutex> lock(mutex);
        auto b = bindings.find(fd);
        if (b == bindings.end() || stopped)
            return failed(10038);
        Operation op{++sequence, fd, send ? Kind::Write : Kind::Read, static_cast<int>(flags), ov, b->second, {}};
        op.buffers.reserve(count);
        for (unsigned i = 0; i < count; ++i)
            op.buffers.push_back({buffers[i].data, buffers[i].length});
        uint32_t bytes = 0;
        uint32_t status = attempt(op, bytes);
        return finish_or_queue(op, status, bytes, transferred);
    }

    int submit_connection(Kind kind, int fd, int target, uint8_t* addresses, int local_size, int peer_size, unsigned* transferred, uintptr_t* ov)
    {
        if (!addresses || !ov || !transferred)
            return failed(10014);
        std::lock_guard<std::mutex> lock(mutex);
        auto binding = bindings.find(fd);
        if (binding == bindings.end() || stopped)
            return failed(10038);
        Operation op{++sequence, fd, kind, 0, ov, binding->second, {}, target, addresses, local_size, peer_size};
        uint32_t bytes = 0, status = 0;
        if (kind == Kind::Accept)
        {
            if (target == fd || target < 0 || local_size < 16 || peer_size < 16)
                return failed(10022);
            status = attempt(op, bytes);
        }
        else
        {
            bool blocking;
            if (nonblocking_call(fd, blocking, [&] { return ::connect(fd, reinterpret_cast<const sockaddr*>(addresses), local_size); }) < 0)
                status = errno == EINPROGRESS || errno == EINTR ? pending_status : socket_status(errno);
            op.addresses = nullptr; // connect consumed the supplied stack address
        }
        return finish_or_queue(op, status, bytes, transferred);
    }

    int finish_or_queue(Operation& op, uint32_t status, uint32_t bytes, unsigned* transferred)
    {
        *transferred = bytes;
        if (status != pending_status)
        {
            complete(op, status, bytes, status == 0 && !op.binding.skip_success);
            return status ? failed(dos_error(status)) : 0;
        }
        if (!start())
            return failed(10055);
        op.overlapped[0] = pending_status;
        op.overlapped[1] = 0;
        pending.push_back(std::move(op));
        wake();
        return failed(997); // ERROR_IO_PENDING
    }

    int cancel(int fd, uintptr_t* ov)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (remove(fd, ov))
            return 1;
        failed(1168); // ERROR_NOT_FOUND when completion won the race
        return 0;
    }

    int result(uintptr_t* ov, unsigned* bytes, unsigned* flags)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!ov || !bytes || !flags)
        {
            failed(10014);
            return 0;
        }
        *bytes = static_cast<unsigned>(ov[1]);
        *flags = 0;
        if (ov[0])
        {
            failed(dos_error(static_cast<int>(ov[0])));
            return 0;
        }
        return 1;
    }

    void close(int fd)
    {
        std::lock_guard<std::mutex> lock(mutex);
        bindings.erase(fd);
        remove(fd, nullptr);
    }

    void stop()
    {
        std::unique_lock<std::mutex> lock(mutex);
        if (stopped)
            return;
        stopped = true;
        remove(-1, nullptr);
        bindings.clear();
        if (wake_fd >= 0)
        {
            wake();
            lock.unlock();
            ::pthread_join(worker, nullptr);
            lock.lock();
            ::close(wake_fd);
            wake_fd = -1;
        }
    }
};

Reactor& reactor()
{
    static Reactor state;
    return state;
}
} // namespace

uint32_t dos_error(int status)
{
    switch (static_cast<uint32_t>(status))
    {
    case 0:
        return 0;
    case pending_status:
        return 996;
    case 0xc0000236:
        return 10061;
    case 0xc000023c:
        return 10051;
    case 0xc000023d:
        return 10065;
    case canceled_status:
        return 995;
    case 0xc000020d:
        return 10054;
    case 0xc0000241:
        return 10053;
    case 0xc000020c:
        return 10057;
    case 0xc00000b5:
        return 10060;
    case 0x80000005:
        return 10040;
    default:
        return 10022;
    }
}

int accept_sync(int fd, void* address, unsigned* length)
{
    for (;;)
    {
        bool blocking = false;
        int value = nonblocking_call(fd, blocking, [&] { return ::accept4(fd, static_cast<sockaddr*>(address), length, SOCK_CLOEXEC); });
        if (value >= 0 || !blocking || errno != EAGAIN)
            return value;
        pollfd desc{fd, POLLIN, 0};
        if (::poll(&desc, 1, -1) < 0)
            return -1;
    }
}

int set_nonblocking(int fd, unsigned* setting)
{
    std::lock_guard<std::mutex> lock(mode_mutex);
    return ::ioctl(fd, FIONBIO, setting);
}

int connect(int fd, const void* addr, int size, unsigned* transferred, uintptr_t* ov)
{
    return reactor().submit_connection(Kind::Connect, fd, -1, static_cast<uint8_t*>(const_cast<void*>(addr)), size, 0, transferred, ov);
}

int accept(int fd, int target, void* buffer, int local_size, int peer_size, unsigned* transferred, uintptr_t* ov)
{
    return reactor().submit_connection(Kind::Accept, fd, target, static_cast<uint8_t*>(buffer), local_size, peer_size, transferred, ov);
}

bool bind(int fd, intptr_t port, uintptr_t key)
{
    return reactor().bind(fd, port, key);
}

int modes(intptr_t fd, int flags)
{
    return reactor().modes(fd, flags);
}

int read(intptr_t fd, const Buffer* buffers, unsigned count, unsigned* bytes, unsigned* flags, uintptr_t* ov, intptr_t callback)
{
    if (!flags)
        return failed(10014);
    return reactor().submit(false, fd, buffers, count, bytes, *flags, ov, callback);
}

int write(intptr_t fd, const Buffer* buffers, unsigned count, unsigned* bytes, unsigned flags, uintptr_t* ov, intptr_t callback)
{
    return reactor().submit(true, fd, buffers, count, bytes, flags, ov, callback);
}

int cancel(intptr_t fd, uintptr_t* ov)
{
    return reactor().cancel(fd, ov);
}

int result(intptr_t, uintptr_t* ov, unsigned* bytes, int wait, unsigned* flags)
{
    if (wait)
    {
        failed(10045);
        return 0;
    }
    return reactor().result(ov, bytes, flags);
}

void closing(int fd)
{
    reactor().close(fd);
}

void shutdown()
{
    reactor().stop();
}
} // namespace leanclr::platform::socket_async
#endif
