#include "bcl/coreclr-net10/platform/rt_sys.h"
#include "bcl/coreclr-net10/platform/bcrypt.h"
#include "host/services.h"
#include <cstdlib>
#include <cstdio>
using leanclr::platform::RtSys;

static const leanclr::Utf16Char* u(const char16_t* text)
{
    return reinterpret_cast<const leanclr::Utf16Char*>(text);
}

#define CHECK(x)                                      \
    do                                                \
    {                                                 \
        if (!(x))                                     \
        {                                             \
            std::fprintf(stderr, "failed: %s\n", #x); \
            return 1;                                 \
        }                                             \
    } while (0)

int main()
{
    using leanclr::host::RandomKind;
    using leanclr::platform::Bcrypt;
    static bool available = true;
    leanclr::host::ServiceCallbacks callbacks{};
    callbacks.random_bytes = [](uint8_t* bytes, size_t length, RandomKind kind)
    {
        if (!available || length != 1 || kind != RandomKind::Cryptographic)
            return false;
        *bytes = 42;
        return true;
    };
    CHECK(leanclr::host::Services::configure(callbacks));
    uint8_t entropy = 0;
    CHECK(Bcrypt::gen_random(0, &entropy, 1, 2) == 0 && entropy == 42);
    CHECK(Bcrypt::gen_random(0, nullptr, 0, 2) == 0);
    CHECK(Bcrypt::gen_random(0, &entropy, -1, 2) != 0);
    available = false;
    CHECK(Bcrypt::gen_random(0, &entropy, 1, 2) != 0);
    auto name = u(u"LEANCLR_ENV_BUFFER_CONTRACT");
    CHECK(RtSys::set_environment_variable(name, u(u"A\u4e2d\U0001f600")) != 0);
    leanclr::Utf16Char buffer[8] = {0x7777};
    CHECK(RtSys::get_environment_variable(name, nullptr, 0) == 5);
    CHECK(RtSys::get_environment_variable(name, buffer, 4) == 5);
#if !LEANCLR_PLATFORM_WIN
    CHECK(buffer[0] == 0x7777);
#endif
    CHECK(RtSys::get_environment_variable(name, buffer, 5) == 4);
    CHECK(buffer[0] == 'A' && buffer[1] == 0x4e2d && buffer[2] == 0xd83d && buffer[3] == 0xde00 && buffer[4] == 0);
    CHECK(RtSys::set_environment_variable(name, nullptr) != 0);
    CHECK(RtSys::get_environment_variable(name, buffer, 8) == 0 && RtSys::get_last_win32_error() == 203);
    CHECK(RtSys::get_environment_variable(nullptr, buffer, 8) == 0 && RtSys::get_last_win32_error() == 87);
    return 0;
}
