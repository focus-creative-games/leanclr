#include "bcl/coreclr-net10/managed_layouts.h"
#include "bcl/coreclr-net10/platform/kernel32.h"
#include "bcl/coreclr-net10/platform/rt_sys.h"
#include <atomic>
#include <thread>

int main()
{
    using leanclr::platform::Kernel32;
    auto main_id = Kernel32::get_current_thread_id();
    int32_t worker_id = 0;
    using leanclr::platform::RtSys;
    std::atomic<bool> ready{false};
    std::atomic<bool> written{false};
    std::thread worker(
        [&]
        {
            worker_id = Kernel32::get_current_thread_id();
            while (!ready.load(std::memory_order_acquire))
                std::this_thread::yield();
            RtSys::set_last_win32_error(42);
            written.store(true, std::memory_order_release);
        });
    RtSys::set_last_win32_error(17);
    ready.store(true, std::memory_order_release);
    while (!written.load(std::memory_order_acquire))
    {
    }
    bool isolated = RtSys::get_last_win32_error() == 17;
    worker.join();
    return isolated && main_id != 0 && worker_id != 0 && main_id != worker_id && main_id == Kernel32::get_current_thread_id() ? 0 : 1;
}
