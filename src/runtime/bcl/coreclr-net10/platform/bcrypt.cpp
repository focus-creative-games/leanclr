#include "bcrypt.h"
#include "host/services.h"

namespace leanclr::platform
{
uint32_t Bcrypt::gen_random(intptr_t algo_handle, uint8_t* buffer, int32_t length, int32_t flags)
{
    constexpr uint32_t invalid_parameter = 0xc000000d;
    constexpr uint32_t unsuccessful = 0xc0000001;
    if (algo_handle != 0 || flags != 2 || length < 0 || (!buffer && length != 0))
        return invalid_parameter;
    return host::Services::random_bytes(buffer, static_cast<size_t>(length), host::RandomKind::Cryptographic) ? 0 : unsuccessful;
}
} // namespace leanclr::platform
