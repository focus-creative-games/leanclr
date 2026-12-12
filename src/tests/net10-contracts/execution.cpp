#include "vm/execution.h"
#include <cstdlib>
#include <thread>

using namespace leanclr::vm;

static void check(bool condition)
{
    if (!condition)
        std::abort();
}

int main()
{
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
