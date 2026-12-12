#include "bcl/coreclr-net10/managed_layouts.h"
#include "bcl/coreclr-net10/platform/kernel32.h"
#include <thread>

int main()
{
    using leanclr::platform::Kernel32;
    auto main_id = Kernel32::get_current_thread_id();
    int32_t worker_id = 0;
    std::thread worker([&] { worker_id = Kernel32::get_current_thread_id(); });
    worker.join();
    return main_id != 0 && worker_id != 0 && main_id != worker_id && main_id == Kernel32::get_current_thread_id() ? 0 : 1;
}
