#include "bcrypt.h"
#include "host/services.h"
#if defined(LEANCLR_EXECUTION_FULL)
#ifdef LEANCLR_PLATFORM_WIN
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/hmac.h>
#endif
#endif

namespace leanclr::platform
{
#if defined(LEANCLR_EXECUTION_FULL)
uint32_t Bcrypt::hash(uintptr_t algorithm, uint8_t* key, int32_t key_size, uint8_t* input, int32_t size, uint8_t* output, int32_t capacity)
{
    constexpr uint32_t invalid = 0xc000000d;
    if (size < 0 || key_size < 0 || capacity < 0 || (!input && size) || (!key && key_size) || !output)
        return invalid;
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<uint32_t>(::BCryptHash(reinterpret_cast<BCRYPT_ALG_HANDLE>(algorithm), key, key_size, input, size, output, capacity));
#else
    // Pseudo-handles are constants embedded in the Windows-flavor CoreLib.
    const bool keyed = algorithm >= 0x91 && algorithm <= 0xd1;
    const EVP_MD* digest;
    switch (keyed ? algorithm - 0x70 : algorithm)
    {
    case 0x21:
        digest = EVP_md5();
        break;
    case 0x31:
        digest = EVP_sha1();
        break;
    case 0x41:
        digest = EVP_sha256();
        break;
    case 0x51:
        digest = EVP_sha384();
        break;
    case 0x61:
        digest = EVP_sha512();
        break;
    default:
        return 0xc00000bb;
    }
    if ((!keyed && key_size) || capacity != EVP_MD_size(digest))
        return invalid;
    unsigned int written = 0;
    const uint8_t empty = 0;
    bool ok = keyed ? HMAC(digest, key ? key : &empty, key_size, input, size, output, &written) != nullptr
                    : EVP_Digest(input, size, output, &written, digest, nullptr) == 1;
    return ok && written == static_cast<unsigned int>(capacity) ? 0 : 0xc0000001;
#endif
}
#endif

uint32_t Bcrypt::gen_random(intptr_t algo_handle, uint8_t* buffer, int32_t length, int32_t flags)
{
    constexpr uint32_t invalid_parameter = 0xc000000d;
    constexpr uint32_t unsuccessful = 0xc0000001;
    if (algo_handle != 0 || flags != 2 || length < 0 || (!buffer && length != 0))
        return invalid_parameter;
    return host::Services::random_bytes(buffer, static_cast<size_t>(length), host::RandomKind::Cryptographic) ? 0 : unsuccessful;
}
} // namespace leanclr::platform
