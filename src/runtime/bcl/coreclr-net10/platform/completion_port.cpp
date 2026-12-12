#include "build_config.h"
#if defined(LEANCLR_EXECUTION_FULL) && !defined(LEANCLR_PLATFORM_WIN)
#include "completion_port.h"
#include "socket_async.h"
#include "kernel32.h"
#include "platform/rt_sys.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <cstring>
#include <algorithm>

namespace leanclr::platform
{
namespace
{
// Layout of CoreLib's OVERLAPPED_ENTRY. A manually posted packet has no
// native I/O status. The entry buffer is written after VM admission resumes.
struct Packet
{
    uintptr_t key;
    intptr_t overlapped;
    uintptr_t internal;
    uint32_t bytes;
};

struct Port
{
    std::deque<Packet> queue;
    std::condition_variable ready;
    bool closed = false;
};

std::mutex port_mutex;
std::unordered_map<intptr_t, std::shared_ptr<Port>> ports;

bool fail(int error)
{
    RtSys::set_last_win32_error(error);
    return false;
}

int receive(intptr_t id, void* entries, int capacity, int timeout)
{
    // The VM needs to remain available while a worker waits for a producer.
    // Stage dequeued packets in native storage before reacquiring admission.
    int count = 0;
    Packet batch[32];
    capacity = std::min(capacity, 32);
    int error = 0;
    {
        vm::NativeWaitScope native(timeout != 0);
        std::unique_lock<std::mutex> lock(port_mutex);
        auto it = ports.find(id);
        if (it == ports.end())
            error = 6; // ERROR_INVALID_HANDLE
        else
        {
            auto port = it->second;
            auto available = [&] { return port->closed || !port->queue.empty() || vm::Thread::stopping_worker(); };
            if (timeout < 0)
                port->ready.wait(lock, available);
            else if (timeout)
                port->ready.wait_for(lock, std::chrono::milliseconds(timeout), available);
            if (port->closed)
                error = 735; // ERROR_ABANDONED_WAIT_0
            else if (port->queue.empty())
                error = 258; // WAIT_TIMEOUT
            else
            {
                while (count < capacity && !port->queue.empty())
                {
                    batch[count] = port->queue.front();
                    port->queue.pop_front();
                    ++count;
                }
            }
        }
    }
    if (error)
        fail(error);
    else
    {
        std::memcpy(entries, batch, static_cast<size_t>(count) * sizeof(Packet));
    }
    return count;
}
} // namespace

intptr_t Kernel32::create_io_completion_port(intptr_t file, intptr_t existing, uintptr_t key, int32_t)
{
#if defined(__linux__)
    if (file != -1 && existing)
    {
        {
            std::lock_guard<std::mutex> lock(port_mutex);
            if (ports.find(existing) == ports.end())
            {
                fail(6);
                return 0;
            }
        }
        return socket_async::bind(static_cast<int>(file), existing, key) ? existing : 0;
    }
#endif
    if (file != -1 || existing)
    {
        fail(50); // File-backed asynchronous I/O requires a native I/O provider.
        return 0;
    }
    auto port = std::make_shared<Port>();
    auto id = reinterpret_cast<intptr_t>(port.get());
    std::lock_guard<std::mutex> lock(port_mutex);
    ports.emplace(id, std::move(port));
    return id;
}

bool Kernel32::post_queued_completion_status(intptr_t id, uint32_t bytes, uintptr_t key, intptr_t overlapped)
{
    std::lock_guard<std::mutex> lock(port_mutex);
    auto it = ports.find(id);
    if (it == ports.end())
        return fail(6);
    it->second->queue.push_back({key, overlapped, 0, bytes});
    it->second->ready.notify_one();
    return true;
}

bool Kernel32::get_queued_completion_status(intptr_t id, uint32_t* bytes, uintptr_t* key, intptr_t* overlapped, int32_t timeout)
{
    if (!bytes || !key || !overlapped)
        return fail(87);
    Packet packet{};
    bool ok = receive(id, &packet, 1, timeout) != 0;
    *bytes = packet.bytes;
    *key = packet.key;
    *overlapped = packet.overlapped;
    return ok;
}

bool Kernel32::get_queued_completion_status_ex(intptr_t id, void* entries, int32_t capacity, int32_t* removed, int32_t timeout, int32_t)
{
    if (!entries || capacity < 1 || !removed)
        return fail(87);
    *removed = receive(id, entries, capacity, timeout);
    return *removed > 0;
}

namespace completion_port
{
bool close(intptr_t id)
{
    std::lock_guard<std::mutex> lock(port_mutex);
    auto it = ports.find(id);
    if (it == ports.end())
        return false;
    it->second->closed = true;
    it->second->ready.notify_all();
    ports.erase(it);
    return true;
}

void wake_stopping_workers()
{
#if defined(__linux__)
    socket_async::shutdown();
#endif
    std::lock_guard<std::mutex> lock(port_mutex);
    for (const auto& item : ports)
        item.second->ready.notify_all();
}
} // namespace completion_port
} // namespace leanclr::platform
#endif
