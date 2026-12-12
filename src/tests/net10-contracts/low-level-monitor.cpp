#include "bcl/coreclr-net10/platform/kernel32.h"
#include "vm/execution.h"
#include <cstdlib>
#include <thread>

using leanclr::platform::Kernel32;
using namespace leanclr::vm;

int main()
{
    ManagedExecutionScope main;
    alignas(void*) unsigned char section[64]{};
    alignas(void*) unsigned char condition[sizeof(void*)]{};
    Kernel32::initialize_critical_section(section);
    Kernel32::initialize_condition_variable(condition);
    Kernel32::enter_critical_section(section);
    Kernel32::enter_critical_section(section);
    Kernel32::leave_critical_section(section);
    if (Kernel32::sleep_condition_variable_cs(condition, section, 1))
        std::abort();
    bool posted = false;
    std::thread sender(
        [&]
        {
            ManagedExecutionScope worker;
            Kernel32::enter_critical_section(section);
            posted = true;
            Kernel32::wake_condition_variable(condition);
            Kernel32::leave_critical_section(section);
        });
    while (!posted)
        if (!Kernel32::sleep_condition_variable_cs(condition, section, 3000))
            std::abort();
    Kernel32::leave_critical_section(section);
    sender.join();
    Kernel32::delete_critical_section(section);
}
