#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
#include "socket_async.h"
#include "kernel32.h"
#include "rt_sys.h"
#include <cerrno>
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

struct Operation
{
    uint64_t id;
    int fd;
    bool send;
    int flags;
    uintptr_t* overlapped;
    Binding binding;
    std::vector<iovec> buffers;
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
        msghdr msg{};
        msg.msg_iov = op.buffers.data();
        msg.msg_iovlen = op.buffers.size();
        ssize_t n;
        do
        {
            n = op.send ? ::sendmsg(op.fd, &msg, op.flags | MSG_DONTWAIT | MSG_NOSIGNAL) : ::recvmsg(op.fd, &msg, op.flags | MSG_DONTWAIT);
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
                descriptors.push_back({op.fd, static_cast<short>(op.send ? POLLOUT : POLLIN), 0});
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
            if ((fd == -1 || it->fd == fd) && (!overlapped || it->overlapped == overlapped))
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
        Operation op{++sequence, fd, send, static_cast<int>(flags), ov, b->second, {}};
        op.buffers.reserve(count);
        for (unsigned i = 0; i < count; ++i)
            op.buffers.push_back({buffers[i].data, buffers[i].length});
        uint32_t bytes = 0;
        uint32_t status = attempt(op, bytes);
        *transferred = bytes;
        if (status != pending_status)
        {
            complete(op, status, bytes, status == 0 && !op.binding.skip_success);
            return status ? failed(dos_error(status)) : 0;
        }
        if (!start())
            return failed(10055);
        ov[0] = pending_status;
        ov[1] = 0;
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
        if (bindings.erase(fd))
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
