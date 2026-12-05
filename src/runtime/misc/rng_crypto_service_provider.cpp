#include "rng_crypto_service_provider.h"

#include "host/services.h"

namespace leanclr::misc
{
// The host owns the entropy source. Mono only requires a nonzero token
// for a live provider, so there is no native object to leak at shutdown.
static constexpr intptr_t provider_token = 1;

bool RngCryptoServiceProvider::open()
{
    return true;
}

intptr_t RngCryptoServiceProvider::initialize(const uint8_t*, intptr_t seed_len)
{
    if (seed_len < 0)
        return 0;
    uint8_t probe = 0;
    return host::Services::random_bytes(&probe, 1, host::RandomKind::Cryptographic) ? provider_token : 0;
}

intptr_t RngCryptoServiceProvider::get_bytes(intptr_t handle, uint8_t* buffer, intptr_t length)
{
    if (handle != provider_token || length < 0 || (!buffer && length))
        return 0;
    if (length && !host::Services::random_bytes(buffer, static_cast<size_t>(length), host::RandomKind::Cryptographic))
        return 0;
    return provider_token;
}

void RngCryptoServiceProvider::close(intptr_t)
{
}
} // namespace leanclr::misc
