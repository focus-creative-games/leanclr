#include "bcl/coreclr-net10/platform/kernel32.h"
#include "vm/execution.h"
#include <cstdlib>
#include <thread>

using leanclr::platform::Kernel32;
using namespace leanclr::vm;

static void check(bool condition)
{
    if (!condition)
        std::abort();
}

int main()
{
    ManagedExecutionScope main;
    auto port = Kernel32::create_io_completion_port(-1, 0, 0, 1);
    check(port != 0);
    uintptr_t key = 0;
    intptr_t overlapped = 0;
    uint32_t bytes = 0;
    check(!Kernel32::get_queued_completion_status(port, &bytes, &key, &overlapped, 0));
    std::thread sender(
        [&]
        {
            ManagedExecutionScope worker;
            check(Kernel32::post_queued_completion_status(port, 17, 23, 37));
        });
    check(Kernel32::get_queued_completion_status(port, &bytes, &key, &overlapped, 5000));
    check(bytes == 17 && key == 23 && overlapped == 37);
    sender.join();
    check(Kernel32::post_queued_completion_status(port, 1, 2, 3));
    check(Kernel32::post_queued_completion_status(port, 4, 5, 6));

    struct Entry
    {
        uintptr_t key;
        intptr_t overlapped;
        uintptr_t internal;
        uint32_t bytes;
    } entries[2]{};

    int32_t removed = 0;
    check(Kernel32::get_queued_completion_status_ex(port, entries, 2, &removed, 0, 0));
    check(removed == 2 && entries[0].key == 2 && entries[1].bytes == 4 && entries[1].overlapped == 6);
    check(Kernel32::close_handle(port));
}
