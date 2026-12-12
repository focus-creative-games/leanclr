#include "vm/execution.h"
#include <cstdlib>
#include <atomic>
#include <thread>

using namespace leanclr::vm;

static void check(bool condition)
{
    if (!condition)
        std::abort();
}

static void check_heap_admission(bool alias, bool writer)
{
    int first = 0, second = 0;
    const void* left[] = {&first};
    const void* right[] = {alias ? &first : &second};
    std::atomic<bool> inside{false}, done{false};
    ManagedExecutionScope main;
    execution.share(left, 1, writer);
    std::thread worker(
        [&]
        {
            ManagedExecutionScope other;
            execution.share(right, 1, writer);
            inside.store(true);
            if (!alias || !writer)
                while (!done.load())
                    std::this_thread::yield();
            execution.end_shared();
        });
    while (!execution.requested())
        std::this_thread::yield();
    execution.poll_shared(); // The worker can now take its exclusive entry ticket.
    if (alias && writer)
    {
        // The older main-thread claim was queued before the worker's share.
        check(!inside.load());
    }
    else
    {
        while (!inside.load())
            std::this_thread::yield();
        check(Execution::shared);
    }
    done.store(true);
    execution.end_shared();
    {
        NativeWaitScope wait;
        worker.join();
    }
    check(inside.load());
}

int main()
{
    check_heap_admission(false, true);
    check_heap_admission(true, false);
    check_heap_admission(true, true);
    int value = 0;
    {
        ManagedExecutionScope outer;
        {
            ManagedExecutionScope inner;
            check(Execution::owned);
        }
        check(Execution::owned);
        std::thread worker(
            [&]
            {
                check(!Execution::owned);
                ManagedExecutionScope managed;
                check(Execution::owned && value == 1);
                value = 2;
            });
        while (!execution.requested())
            std::this_thread::yield();
        value = 1;
        {
            NativeWaitScope wait;
            check(!Execution::owned);
            worker.join();
            // A synchronous callback from a blocking native call must reacquire.
            ManagedExecutionScope callback;
            check(Execution::owned && value == 2);
        }
        check(Execution::owned);
    }
    check(!Execution::owned);
}
