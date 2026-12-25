#include "bcrypt.h"

#include <cstdint>

#include "platform/rt_time.h"

namespace leanclr
{
namespace platform
{

namespace
{

// A tiny, non-cryptographic PRNG used to back the managed BCryptGenRandom
// P/Invoke. We intentionally pick xorshift64* (Marsaglia, 2003) -- it is a
// few lines of code, has reasonable statistical quality for non-security
// purposes, needs only 64 bits of state, and has no external dependencies.
//
// NOTE: This is NOT cryptographically secure. If managed code relies on
// BCryptGenRandom for security-sensitive randomness, wire this up to the
// platform CSPRNG (BCryptGenRandom on Windows, /dev/urandom on POSIX,
// crypto.getRandomValues in wasm) instead.

class XorShift64
{
  public:
    explicit XorShift64(uint64_t seed) noexcept : _state(seed != 0 ? seed : kFallbackSeed)
    {
    }

    uint64_t next() noexcept
    {
        uint64_t x = _state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        _state = x;
        // The multiplier gives xorshift64* its improved avalanche over plain xorshift64.
        return x * 0x2545F4914F6CDD1DULL;
    }

  private:
    static constexpr uint64_t kFallbackSeed = 0x9E3779B97F4A7C15ULL; // 2^64 / phi
    uint64_t _state;
};

// Lazy-initialized, process-wide PRNG. Access is NOT synchronized: under a
// concurrent call the worst case is that two threads observe overlapping
// state, which only affects statistical distribution -- acceptable for a
// non-cryptographic generator. Introducing a mutex or <atomic> here would be
// overkill and isn't used elsewhere in the runtime.
uint64_t build_initial_seed() noexcept
{
    // Mix nanosecond clock with the address of a local variable. The address
    // adds a bit of per-process entropy (ASLR) and cannot be predicted solely
    // from the time.
    uint64_t t = static_cast<uint64_t>(os::Time::get_current_time_nanos());
    uint64_t a = reinterpret_cast<uintptr_t>(&t);
    // SplitMix64 finalizer for a strong avalanche from the combined bits.
    uint64_t z = t ^ (a + 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z = z ^ (z >> 31);
    return z;
}

XorShift64& get_rng() noexcept
{
    static XorShift64 rng(build_initial_seed());
    return rng;
}

} // namespace

void Bcrypt::gen_random(intptr_t /*algo_handle*/, uint8_t* buffer, int32_t length, int32_t /*flags*/)
{
    if (buffer == nullptr || length <= 0)
        return;

    XorShift64& rng = get_rng();

    int32_t i = 0;
    // Fill 8 bytes at a time.
    while (length - i >= 8)
    {
        uint64_t r = rng.next();
        buffer[i + 0] = static_cast<uint8_t>(r);
        buffer[i + 1] = static_cast<uint8_t>(r >> 8);
        buffer[i + 2] = static_cast<uint8_t>(r >> 16);
        buffer[i + 3] = static_cast<uint8_t>(r >> 24);
        buffer[i + 4] = static_cast<uint8_t>(r >> 32);
        buffer[i + 5] = static_cast<uint8_t>(r >> 40);
        buffer[i + 6] = static_cast<uint8_t>(r >> 48);
        buffer[i + 7] = static_cast<uint8_t>(r >> 56);
        i += 8;
    }

    // Tail (< 8 bytes).
    if (i < length)
    {
        uint64_t r = rng.next();
        for (int shift = 0; i < length; ++i, shift += 8)
            buffer[i] = static_cast<uint8_t>(r >> shift);
    }
}

namespace
{

constexpr int32_t kStatusSuccess = 0;
constexpr int32_t kStatusInvalidParameter = static_cast<int32_t>(0xC000000Du);
constexpr int32_t kStatusInvalidHandle = static_cast<int32_t>(0xC0000008u);
constexpr int32_t kStatusNotSupported = static_cast<int32_t>(0xC00000BBu);
constexpr int32_t kStatusBufferTooSmall = static_cast<int32_t>(0xC0000023u);

constexpr uintptr_t kAlgMd5 = 0x00000021u;
constexpr uintptr_t kAlgSha1 = 0x00000031u;
constexpr uintptr_t kAlgSha256 = 0x00000041u;
constexpr uintptr_t kAlgHmacMd5 = 0x00000091u;
constexpr uintptr_t kAlgHmacSha1 = 0x000000A1u;
constexpr uintptr_t kAlgHmacSha256 = 0x000000B1u;
constexpr uintptr_t kAlgAesPseudo = 0x00000111u;

enum class AesChainingMode : uint8_t
{
    Cbc = 0,
    Ecb = 1,
};

struct BcryptAesAlg
{
    uint32_t magic;
    AesChainingMode mode;
    static constexpr uint32_t kMagic = 0x41455341u; // "AESA"
};

struct BcryptAesKey
{
    uint32_t magic;
    AesChainingMode mode;
    int nr; // 10, 12, or 14
    uint32_t rk[60];
    static constexpr uint32_t kMagic = 0x4145534Bu; // "AESK"
};

static const uint8_t kAesSbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t kAesInvSbox[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
};

static inline uint8_t aes_xtime(uint8_t x) noexcept
{
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80u) ? 0x1Bu : 0x00u));
}

static inline uint8_t aes_mul(uint8_t a, uint8_t b) noexcept
{
    uint8_t res = 0;
    for (int i = 0; i < 8; ++i)
    {
        if (b & 1u) res ^= a;
        a = aes_xtime(a);
        b >>= 1;
    }
    return res;
}

static bool aes_expand_key(BcryptAesKey* key, const uint8_t* secret, int32_t secret_len) noexcept
{
    int nk = 0;
    if (secret_len == 16) { nk = 4; key->nr = 10; }
    else if (secret_len == 24) { nk = 6; key->nr = 12; }
    else if (secret_len == 32) { nk = 8; key->nr = 14; }
    else return false;

    static const uint32_t rcon[11] = {
        0x00000000u, 0x01000000u, 0x02000000u, 0x04000000u, 0x08000000u,
        0x10000000u, 0x20000000u, 0x40000000u, 0x80000000u, 0x1B000000u, 0x36000000u
    };
    const int total_words = 4 * (key->nr + 1);
    for (int i = 0; i < nk; ++i)
    {
        key->rk[i] = (static_cast<uint32_t>(secret[4 * i]) << 24) |
                     (static_cast<uint32_t>(secret[4 * i + 1]) << 16) |
                     (static_cast<uint32_t>(secret[4 * i + 2]) << 8) |
                     static_cast<uint32_t>(secret[4 * i + 3]);
    }
    for (int i = nk; i < total_words; ++i)
    {
        uint32_t temp = key->rk[i - 1];
        if (i % nk == 0)
        {
            temp = (static_cast<uint32_t>(kAesSbox[(temp >> 16) & 0xFFu]) << 24) |
                   (static_cast<uint32_t>(kAesSbox[(temp >> 8) & 0xFFu]) << 16) |
                   (static_cast<uint32_t>(kAesSbox[temp & 0xFFu]) << 8) |
                   static_cast<uint32_t>(kAesSbox[(temp >> 24) & 0xFFu]);
            temp ^= rcon[i / nk];
        }
        else if (nk > 6 && (i % nk == 4))
        {
            temp = (static_cast<uint32_t>(kAesSbox[(temp >> 24) & 0xFFu]) << 24) |
                   (static_cast<uint32_t>(kAesSbox[(temp >> 16) & 0xFFu]) << 16) |
                   (static_cast<uint32_t>(kAesSbox[(temp >> 8) & 0xFFu]) << 8) |
                   static_cast<uint32_t>(kAesSbox[temp & 0xFFu]);
        }
        key->rk[i] = key->rk[i - nk] ^ temp;
    }
    return true;
}

static void aes_add_round_key(uint8_t s[16], const uint32_t* rk) noexcept
{
    for (int c = 0; c < 4; ++c)
    {
        uint32_t w = rk[c];
        s[4 * c + 0] ^= static_cast<uint8_t>(w >> 24);
        s[4 * c + 1] ^= static_cast<uint8_t>(w >> 16);
        s[4 * c + 2] ^= static_cast<uint8_t>(w >> 8);
        s[4 * c + 3] ^= static_cast<uint8_t>(w);
    }
}

static void aes_encrypt_block(const BcryptAesKey* key, const uint8_t in[16], uint8_t out[16]) noexcept
{
    uint8_t s[16];
    for (int i = 0; i < 16; ++i) s[i] = in[i];
    aes_add_round_key(s, key->rk);
    for (int r = 1; r <= key->nr; ++r)
    {
        for (int i = 0; i < 16; ++i) s[i] = kAesSbox[s[i]];
        uint8_t t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
        if (r < key->nr)
        {
            for (int c = 0; c < 4; ++c)
            {
                uint8_t a0 = s[4 * c + 0], a1 = s[4 * c + 1], a2 = s[4 * c + 2], a3 = s[4 * c + 3];
                uint8_t x = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                s[4 * c + 0] ^= x ^ aes_xtime(static_cast<uint8_t>(a0 ^ a1));
                s[4 * c + 1] ^= x ^ aes_xtime(static_cast<uint8_t>(a1 ^ a2));
                s[4 * c + 2] ^= x ^ aes_xtime(static_cast<uint8_t>(a2 ^ a3));
                s[4 * c + 3] ^= x ^ aes_xtime(static_cast<uint8_t>(a3 ^ a0));
            }
        }
        aes_add_round_key(s, key->rk + 4 * r);
    }
    for (int i = 0; i < 16; ++i) out[i] = s[i];
}

static void aes_decrypt_block(const BcryptAesKey* key, const uint8_t in[16], uint8_t out[16]) noexcept
{
    uint8_t s[16];
    for (int i = 0; i < 16; ++i) s[i] = in[i];
    aes_add_round_key(s, key->rk + 4 * key->nr);
    for (int r = key->nr - 1; r >= 0; --r)
    {
        uint8_t t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
        for (int i = 0; i < 16; ++i) s[i] = kAesInvSbox[s[i]];
        aes_add_round_key(s, key->rk + 4 * r);
        if (r > 0)
        {
            for (int c = 0; c < 4; ++c)
            {
                uint8_t a0 = s[4 * c + 0], a1 = s[4 * c + 1], a2 = s[4 * c + 2], a3 = s[4 * c + 3];
                s[4 * c + 0] = static_cast<uint8_t>(aes_mul(a0, 14) ^ aes_mul(a1, 11) ^ aes_mul(a2, 13) ^ aes_mul(a3, 9));
                s[4 * c + 1] = static_cast<uint8_t>(aes_mul(a0, 9)  ^ aes_mul(a1, 14) ^ aes_mul(a2, 11) ^ aes_mul(a3, 13));
                s[4 * c + 2] = static_cast<uint8_t>(aes_mul(a0, 13) ^ aes_mul(a1, 9)  ^ aes_mul(a2, 14) ^ aes_mul(a3, 11));
                s[4 * c + 3] = static_cast<uint8_t>(aes_mul(a0, 11) ^ aes_mul(a1, 13) ^ aes_mul(a2, 9)  ^ aes_mul(a3, 14));
            }
        }
    }
    for (int i = 0; i < 16; ++i) out[i] = s[i];
}

enum class HashKind : uint8_t
{
    None = 0,
    Md5,
    Sha1,
    Sha256,
};

struct Md5State
{
    uint32_t h[4];
    uint64_t total_bits;
    uint8_t buf[64];
    size_t buf_len;

    void init() noexcept
    {
        h[0] = 0x67452301u;
        h[1] = 0xefcdab89u;
        h[2] = 0x98badcfeu;
        h[3] = 0x10325476u;
        total_bits = 0;
        buf_len = 0;
    }

    static uint32_t rotl(uint32_t x, uint32_t n) noexcept { return (x << n) | (x >> (32u - n)); }

    void process_block(const uint8_t block[64]) noexcept
    {
        static const uint32_t k[64] = {
            0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
            0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
            0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
            0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
            0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
            0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
            0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
            0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
        };
        static const uint32_t s[64] = {
            7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
            5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
            4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
            6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
        };
        uint32_t m[16];
        for (int i = 0; i < 16; ++i)
        {
            m[i] = static_cast<uint32_t>(block[i * 4]) | (static_cast<uint32_t>(block[i * 4 + 1]) << 8) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 16) | (static_cast<uint32_t>(block[i * 4 + 3]) << 24);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        for (uint32_t i = 0; i < 64; ++i)
        {
            uint32_t f, g;
            if (i < 16) { f = (b & c) | ((~b) & d); g = i; }
            else if (i < 32) { f = (d & b) | ((~d) & c); g = (5u * i + 1u) & 15u; }
            else if (i < 48) { f = b ^ c ^ d; g = (3u * i + 5u) & 15u; }
            else { f = c ^ (b | (~d)); g = (7u * i) & 15u; }
            uint32_t tmp = d;
            d = c;
            c = b;
            b = b + rotl(a + f + k[i] + m[g], s[i]);
            a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    }

    void update(const uint8_t* data, size_t len) noexcept
    {
        total_bits += static_cast<uint64_t>(len) * 8u;
        size_t i = 0;
        if (buf_len > 0)
        {
            while (i < len && buf_len < 64) buf[buf_len++] = data[i++];
            if (buf_len == 64) { process_block(buf); buf_len = 0; }
        }
        while (i + 64 <= len) { process_block(data + i); i += 64; }
        while (i < len) buf[buf_len++] = data[i++];
    }

    void finish(uint8_t out[16]) noexcept
    {
        buf[buf_len++] = 0x80u;
        if (buf_len > 56)
        {
            while (buf_len < 64) buf[buf_len++] = 0;
            process_block(buf);
            buf_len = 0;
        }
        while (buf_len < 56) buf[buf_len++] = 0;
        for (int i = 0; i < 8; ++i) buf[56 + i] = static_cast<uint8_t>((total_bits >> (i * 8)) & 0xFFu);
        process_block(buf);
        for (int i = 0; i < 4; ++i)
        {
            out[i * 4 + 0] = static_cast<uint8_t>(h[i] & 0xFFu);
            out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
            out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
            out[i * 4 + 3] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
        }
    }
};

struct Sha1State
{
    uint32_t h[5];
    uint64_t total_bits;
    uint8_t buf[64];
    size_t buf_len;

    void init() noexcept
    {
        h[0] = 0x67452301u;
        h[1] = 0xEFCDAB89u;
        h[2] = 0x98BADCFEu;
        h[3] = 0x10325476u;
        h[4] = 0xC3D2E1F0u;
        total_bits = 0;
        buf_len = 0;
    }

    static uint32_t rotl(uint32_t x, uint32_t n) noexcept { return (x << n) | (x >> (32u - n)); }

    void process_block(const uint8_t block[64]) noexcept
    {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i)
        {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i)
        {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            uint32_t tmp = rotl(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rotl(b, 30); b = a; a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }

    void update(const uint8_t* data, size_t len) noexcept
    {
        total_bits += static_cast<uint64_t>(len) * 8u;
        size_t i = 0;
        if (buf_len > 0)
        {
            while (i < len && buf_len < 64) buf[buf_len++] = data[i++];
            if (buf_len == 64) { process_block(buf); buf_len = 0; }
        }
        while (i + 64 <= len) { process_block(data + i); i += 64; }
        while (i < len) buf[buf_len++] = data[i++];
    }

    void finish(uint8_t out[20]) noexcept
    {
        buf[buf_len++] = 0x80u;
        if (buf_len > 56)
        {
            while (buf_len < 64) buf[buf_len++] = 0;
            process_block(buf);
            buf_len = 0;
        }
        while (buf_len < 56) buf[buf_len++] = 0;
        for (int i = 0; i < 8; ++i) buf[56 + i] = static_cast<uint8_t>((total_bits >> ((7 - i) * 8)) & 0xFFu);
        process_block(buf);
        for (int i = 0; i < 5; ++i)
        {
            out[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
            out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
            out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
            out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
        }
    }
};

struct Sha256State
{
    uint32_t h[8];
    uint64_t total_bits;
    uint8_t buf[64];
    size_t buf_len;

    void init() noexcept
    {
        h[0] = 0x6a09e667u; h[1] = 0xbb67ae85u; h[2] = 0x3c6ef372u; h[3] = 0xa54ff53au;
        h[4] = 0x510e527fu; h[5] = 0x9b05688cu; h[6] = 0x1f83d9abu; h[7] = 0x5be0cd19u;
        total_bits = 0;
        buf_len = 0;
    }

    static uint32_t rotr(uint32_t x, uint32_t n) noexcept { return (x >> n) | (x << (32u - n)); }

    void process_block(const uint8_t block[64]) noexcept
    {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
        {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i)
        {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void update(const uint8_t* data, size_t len) noexcept
    {
        total_bits += static_cast<uint64_t>(len) * 8u;
        size_t i = 0;
        if (buf_len > 0)
        {
            while (i < len && buf_len < 64) buf[buf_len++] = data[i++];
            if (buf_len == 64) { process_block(buf); buf_len = 0; }
        }
        while (i + 64 <= len) { process_block(data + i); i += 64; }
        while (i < len) buf[buf_len++] = data[i++];
    }

    void finish(uint8_t out[32]) noexcept
    {
        buf[buf_len++] = 0x80u;
        if (buf_len > 56)
        {
            while (buf_len < 64) buf[buf_len++] = 0;
            process_block(buf);
            buf_len = 0;
        }
        while (buf_len < 56) buf[buf_len++] = 0;
        for (int i = 0; i < 8; ++i) buf[56 + i] = static_cast<uint8_t>((total_bits >> ((7 - i) * 8)) & 0xFFu);
        process_block(buf);
        for (int i = 0; i < 8; ++i)
        {
            out[i * 4 + 0] = static_cast<uint8_t>((h[i] >> 24) & 0xFFu);
            out[i * 4 + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xFFu);
            out[i * 4 + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xFFu);
            out[i * 4 + 3] = static_cast<uint8_t>(h[i] & 0xFFu);
        }
    }
};

struct BcryptHashContext
{
    HashKind kind;
    bool is_hmac;
    bool reusable;
    uint8_t o_key_pad[64];
    uint8_t i_key_pad[64];
    union
    {
        Md5State md5;
        Sha1State sha1;
        Sha256State sha256;
    } state;

    int32_t digest_size() const noexcept
    {
        switch (kind)
        {
        case HashKind::Md5: return 16;
        case HashKind::Sha1: return 20;
        case HashKind::Sha256: return 32;
        default: return 0;
        }
    }

    void reset_inner() noexcept
    {
        switch (kind)
        {
        case HashKind::Md5: state.md5.init(); break;
        case HashKind::Sha1: state.sha1.init(); break;
        case HashKind::Sha256: state.sha256.init(); break;
        default: break;
        }
        if (is_hmac)
        {
            update(i_key_pad, 64);
        }
    }

    void init(HashKind k, bool hmac, bool reuse, const uint8_t* secret, int32_t secret_len) noexcept
    {
        kind = k;
        is_hmac = hmac;
        reusable = reuse;
        if (hmac)
        {
            uint8_t key_block[64]{};
            if (secret && secret_len > 0)
            {
                if (secret_len > 64)
                {
                    BcryptHashContext tmp{};
                    tmp.init(k, false, false, nullptr, 0);
                    tmp.update(secret, static_cast<size_t>(secret_len));
                    tmp.finish(key_block);
                }
                else
                {
                    for (int32_t i = 0; i < secret_len; ++i) key_block[i] = secret[i];
                }
            }
            for (int i = 0; i < 64; ++i)
            {
                o_key_pad[i] = static_cast<uint8_t>(key_block[i] ^ 0x5Cu);
                i_key_pad[i] = static_cast<uint8_t>(key_block[i] ^ 0x36u);
            }
        }
        reset_inner();
    }

    void update(const uint8_t* data, size_t len) noexcept
    {
        if (!data || len == 0) return;
        switch (kind)
        {
        case HashKind::Md5: state.md5.update(data, len); break;
        case HashKind::Sha1: state.sha1.update(data, len); break;
        case HashKind::Sha256: state.sha256.update(data, len); break;
        default: break;
        }
    }

    void finish(uint8_t* out) noexcept
    {
        uint8_t inner[32]{};
        switch (kind)
        {
        case HashKind::Md5: state.md5.finish(inner); break;
        case HashKind::Sha1: state.sha1.finish(inner); break;
        case HashKind::Sha256: state.sha256.finish(inner); break;
        default: break;
        }
        int32_t dlen = digest_size();
        if (is_hmac)
        {
            BcryptHashContext outer{};
            outer.init(kind, false, false, nullptr, 0);
            outer.update(o_key_pad, 64);
            outer.update(inner, static_cast<size_t>(dlen));
            outer.finish(out);
        }
        else
        {
            for (int32_t i = 0; i < dlen; ++i) out[i] = inner[i];
        }
        if (reusable)
        {
            reset_inner();
        }
    }
};

bool resolve_hash_alg(uintptr_t handle, HashKind& kind, bool& is_hmac) noexcept
{
    switch (handle)
    {
    case kAlgMd5: kind = HashKind::Md5; is_hmac = false; return true;
    case kAlgSha1: kind = HashKind::Sha1; is_hmac = false; return true;
    case kAlgSha256: kind = HashKind::Sha256; is_hmac = false; return true;
    case kAlgHmacMd5: kind = HashKind::Md5; is_hmac = true; return true;
    case kAlgHmacSha1: kind = HashKind::Sha1; is_hmac = true; return true;
    case kAlgHmacSha256: kind = HashKind::Sha256; is_hmac = true; return true;
    default: return false;
    }
}

bool utf16_equals_ascii(const Utf16Char* u16, const char* ascii) noexcept
{
    if (!u16 || !ascii) return false;
    size_t i = 0;
    while (ascii[i] != '\0')
    {
        if (u16[i] != static_cast<Utf16Char>(static_cast<unsigned char>(ascii[i]))) return false;
        ++i;
    }
    return u16[i] == 0;
}

} // namespace

int32_t Bcrypt::hash(uintptr_t algo_handle, const uint8_t* secret, int32_t secret_len, const uint8_t* input, int32_t input_len, uint8_t* output,
                     int32_t output_len)
{
    HashKind kind = HashKind::None;
    bool is_hmac = false;
    if (!resolve_hash_alg(algo_handle, kind, is_hmac))
    {
        return kStatusNotSupported;
    }
    BcryptHashContext ctx{};
    ctx.init(kind, is_hmac, false, secret, secret_len);
    if (output == nullptr || output_len < ctx.digest_size())
    {
        return kStatusBufferTooSmall;
    }
    if (input != nullptr && input_len > 0)
    {
        ctx.update(input, static_cast<size_t>(input_len));
    }
    ctx.finish(output);
    return kStatusSuccess;
}

int32_t Bcrypt::open_algorithm_provider(intptr_t* algo_handle, const Utf16Char* alg_id, const Utf16Char*, uint32_t flags)
{
    if (!algo_handle || !alg_id) return kStatusInvalidParameter;
    const bool hmac = (flags & 0x00000008u) != 0;
    if (utf16_equals_ascii(alg_id, "MD5")) { *algo_handle = static_cast<intptr_t>(hmac ? kAlgHmacMd5 : kAlgMd5); return kStatusSuccess; }
    if (utf16_equals_ascii(alg_id, "SHA1")) { *algo_handle = static_cast<intptr_t>(hmac ? kAlgHmacSha1 : kAlgSha1); return kStatusSuccess; }
    if (utf16_equals_ascii(alg_id, "SHA256")) { *algo_handle = static_cast<intptr_t>(hmac ? kAlgHmacSha256 : kAlgSha256); return kStatusSuccess; }
    if (utf16_equals_ascii(alg_id, "AES"))
    {
        auto* aes = new BcryptAesAlg{BcryptAesAlg::kMagic, AesChainingMode::Cbc};
        *algo_handle = reinterpret_cast<intptr_t>(aes);
        return kStatusSuccess;
    }
    return kStatusNotSupported;
}

int32_t Bcrypt::close_algorithm_provider(intptr_t algo_handle, uint32_t)
{
    uintptr_t u = static_cast<uintptr_t>(algo_handle);
    if (u > 0x1000u)
    {
        auto* aes = reinterpret_cast<BcryptAesAlg*>(algo_handle);
        if (aes && aes->magic == BcryptAesAlg::kMagic)
        {
            aes->magic = 0;
            delete aes;
        }
    }
    return kStatusSuccess;
}

int32_t Bcrypt::create_hash(uintptr_t algo_handle, intptr_t* hash_handle, void*, int32_t, const uint8_t* secret, int32_t secret_len, uint32_t flags)
{
    if (!hash_handle) return kStatusInvalidParameter;
    HashKind kind = HashKind::None;
    bool is_hmac = false;
    if (!resolve_hash_alg(algo_handle, kind, is_hmac))
    {
        return kStatusNotSupported;
    }
    auto* ctx = new BcryptHashContext();
    const bool reusable = (flags & 0x00000020u) != 0;
    ctx->init(kind, is_hmac, reusable, secret, secret_len);
    *hash_handle = reinterpret_cast<intptr_t>(ctx);
    return kStatusSuccess;
}

int32_t Bcrypt::hash_data(intptr_t hash_handle, const uint8_t* input, int32_t input_len, uint32_t)
{
    auto* ctx = reinterpret_cast<BcryptHashContext*>(hash_handle);
    if (!ctx) return kStatusInvalidHandle;
    if (input && input_len > 0)
    {
        ctx->update(input, static_cast<size_t>(input_len));
    }
    return kStatusSuccess;
}

int32_t Bcrypt::finish_hash(intptr_t hash_handle, uint8_t* output, int32_t output_len, uint32_t)
{
    auto* ctx = reinterpret_cast<BcryptHashContext*>(hash_handle);
    if (!ctx) return kStatusInvalidHandle;
    if (!output || output_len < ctx->digest_size()) return kStatusBufferTooSmall;
    ctx->finish(output);
    return kStatusSuccess;
}

int32_t Bcrypt::destroy_hash(intptr_t hash_handle)
{
    auto* ctx = reinterpret_cast<BcryptHashContext*>(hash_handle);
    delete ctx;
    return kStatusSuccess;
}

int32_t Bcrypt::get_property(intptr_t object_handle, const Utf16Char* property_name, uint8_t* output, int32_t output_len, int32_t* result_len, uint32_t)
{
    if (!property_name || !result_len) return kStatusInvalidParameter;
    HashKind kind = HashKind::None;
    bool is_hmac = false;
    if (resolve_hash_alg(static_cast<uintptr_t>(object_handle), kind, is_hmac))
    {
        int32_t val = 0;
        if (utf16_equals_ascii(property_name, "HashDigestLength"))
        {
            val = (kind == HashKind::Md5) ? 16 : (kind == HashKind::Sha1 ? 20 : 32);
        }
        else if (utf16_equals_ascii(property_name, "ObjectLength"))
        {
            val = static_cast<int32_t>(sizeof(BcryptHashContext));
        }
        else
        {
            return kStatusNotSupported;
        }
        *result_len = 4;
        if (output && output_len >= 4)
        {
            output[0] = static_cast<uint8_t>(val & 0xFF);
            output[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
            output[2] = static_cast<uint8_t>((val >> 16) & 0xFF);
            output[3] = static_cast<uint8_t>((val >> 24) & 0xFF);
        }
        return kStatusSuccess;
    }

    uintptr_t u = static_cast<uintptr_t>(object_handle);
    bool is_aes = (u == kAlgAesPseudo);
    if (!is_aes && u > 0x1000u)
    {
        auto* magic_ptr = reinterpret_cast<const uint32_t*>(object_handle);
        is_aes = (*magic_ptr == BcryptAesAlg::kMagic || *magic_ptr == BcryptAesKey::kMagic);
    }
    if (is_aes)
    {
        int32_t val = 0;
        if (utf16_equals_ascii(property_name, "BlockLength"))
        {
            val = 16;
        }
        else if (utf16_equals_ascii(property_name, "ObjectLength"))
        {
            val = static_cast<int32_t>(sizeof(BcryptAesKey));
        }
        else
        {
            return kStatusNotSupported;
        }
        *result_len = 4;
        if (output && output_len >= 4)
        {
            output[0] = static_cast<uint8_t>(val & 0xFF);
            output[1] = static_cast<uint8_t>((val >> 8) & 0xFF);
            output[2] = static_cast<uint8_t>((val >> 16) & 0xFF);
            output[3] = static_cast<uint8_t>((val >> 24) & 0xFF);
        }
        return kStatusSuccess;
    }
    return kStatusNotSupported;
}

int32_t Bcrypt::set_property(intptr_t object_handle, const Utf16Char* property_name, const void* input, int32_t, uint32_t)
{
    if (!property_name) return kStatusInvalidParameter;
    uintptr_t u = static_cast<uintptr_t>(object_handle);
    if (u > 0x1000u)
    {
        auto* magic_ptr = reinterpret_cast<uint32_t*>(object_handle);
        if (*magic_ptr == BcryptAesAlg::kMagic)
        {
            auto* aes = reinterpret_cast<BcryptAesAlg*>(object_handle);
            if (utf16_equals_ascii(property_name, "ChainingMode") && input)
            {
                const auto* mode_str = reinterpret_cast<const Utf16Char*>(input);
                if (utf16_equals_ascii(mode_str, "ChainingModeCBC"))
                {
                    aes->mode = AesChainingMode::Cbc;
                    return kStatusSuccess;
                }
                if (utf16_equals_ascii(mode_str, "ChainingModeECB"))
                {
                    aes->mode = AesChainingMode::Ecb;
                    return kStatusSuccess;
                }
                return kStatusNotSupported;
            }
            return kStatusSuccess;
        }
    }
    return kStatusSuccess;
}

int32_t Bcrypt::generate_symmetric_key(uintptr_t algo_handle, intptr_t* key_handle, void*, int32_t, const uint8_t* secret, int32_t secret_len, uint32_t)
{
    if (!key_handle || !secret) return kStatusInvalidParameter;
    AesChainingMode mode = AesChainingMode::Cbc;
    if (algo_handle > 0x1000u)
    {
        auto* aes = reinterpret_cast<BcryptAesAlg*>(algo_handle);
        if (aes->magic != BcryptAesAlg::kMagic) return kStatusInvalidHandle;
        mode = aes->mode;
    }
    else if (algo_handle != kAlgAesPseudo)
    {
        return kStatusNotSupported;
    }
    auto* key = new BcryptAesKey{};
    key->magic = BcryptAesKey::kMagic;
    key->mode = mode;
    if (!aes_expand_key(key, secret, secret_len))
    {
        delete key;
        return kStatusInvalidParameter;
    }
    *key_handle = reinterpret_cast<intptr_t>(key);
    return kStatusSuccess;
}

int32_t Bcrypt::import_key(intptr_t algo_handle, intptr_t, const Utf16Char* blob_type, intptr_t* key_handle, void*, int32_t, const uint8_t* input,
                           int32_t input_len, uint32_t flags)
{
    if (!blob_type || !key_handle || !input) return kStatusInvalidParameter;
    if (!utf16_equals_ascii(blob_type, "KeyDataBlob")) return kStatusNotSupported;
    if (input_len < 12) return kStatusInvalidParameter;
    uint32_t cb_key_data = static_cast<uint32_t>(input[8]) | (static_cast<uint32_t>(input[9]) << 8) |
                           (static_cast<uint32_t>(input[10]) << 16) | (static_cast<uint32_t>(input[11]) << 24);
    if (12 + static_cast<int32_t>(cb_key_data) > input_len) return kStatusInvalidParameter;
    return generate_symmetric_key(static_cast<uintptr_t>(algo_handle), key_handle, nullptr, 0, input + 12, static_cast<int32_t>(cb_key_data), flags);
}

int32_t Bcrypt::destroy_key(intptr_t key_handle)
{
    uintptr_t u = static_cast<uintptr_t>(key_handle);
    if (u > 0x1000u)
    {
        auto* key = reinterpret_cast<BcryptAesKey*>(key_handle);
        if (key && key->magic == BcryptAesKey::kMagic)
        {
            key->magic = 0;
            delete key;
        }
    }
    return kStatusSuccess;
}

int32_t Bcrypt::encrypt(intptr_t key_handle, const uint8_t* input, int32_t input_len, void*, uint8_t* iv, int32_t iv_len, uint8_t* output,
                        int32_t output_len, int32_t* result_len, uint32_t flags)
{
    auto* key = reinterpret_cast<BcryptAesKey*>(key_handle);
    if (!key || key->magic != BcryptAesKey::kMagic) return kStatusInvalidHandle;
    if (!result_len || input_len < 0) return kStatusInvalidParameter;

    const bool block_padding = (flags & 0x00000001u) != 0;
    const int32_t required = block_padding ? ((input_len / 16) + 1) * 16 : input_len;
    if (!block_padding && (input_len % 16) != 0) return kStatusInvalidParameter;
    *result_len = required;
    if (!output) return kStatusSuccess;
    if (output_len < required) return kStatusBufferTooSmall;
    if (key->mode == AesChainingMode::Cbc && (!iv || iv_len < 16)) return kStatusInvalidParameter;

    uint8_t state_iv[16]{};
    if (key->mode == AesChainingMode::Cbc)
    {
        for (int i = 0; i < 16; ++i) state_iv[i] = iv[i];
    }

    int32_t pos = 0;
    while (pos < required)
    {
        uint8_t block[16]{};
        if (pos + 16 <= input_len)
        {
            for (int i = 0; i < 16; ++i) block[i] = input[pos + i];
        }
        else
        {
            int32_t rem = input_len - pos;
            uint8_t pad = static_cast<uint8_t>(16 - rem);
            for (int i = 0; i < rem; ++i) block[i] = input[pos + i];
            for (int i = rem; i < 16; ++i) block[i] = pad;
        }
        if (key->mode == AesChainingMode::Cbc)
        {
            for (int i = 0; i < 16; ++i) block[i] ^= state_iv[i];
        }
        uint8_t enc[16];
        aes_encrypt_block(key, block, enc);
        for (int i = 0; i < 16; ++i) output[pos + i] = enc[i];
        if (key->mode == AesChainingMode::Cbc)
        {
            for (int i = 0; i < 16; ++i) state_iv[i] = enc[i];
        }
        pos += 16;
    }
    if (key->mode == AesChainingMode::Cbc)
    {
        for (int i = 0; i < 16; ++i) iv[i] = state_iv[i];
    }
    return kStatusSuccess;
}

int32_t Bcrypt::decrypt(intptr_t key_handle, const uint8_t* input, int32_t input_len, void*, uint8_t* iv, int32_t iv_len, uint8_t* output,
                        int32_t output_len, int32_t* result_len, uint32_t flags)
{
    auto* key = reinterpret_cast<BcryptAesKey*>(key_handle);
    if (!key || key->magic != BcryptAesKey::kMagic) return kStatusInvalidHandle;
    if (!result_len || input_len < 0 || (input_len % 16) != 0) return kStatusInvalidParameter;

    const bool block_padding = (flags & 0x00000001u) != 0;
    if (!output)
    {
        *result_len = input_len;
        return kStatusSuccess;
    }
    if (output_len < input_len) return kStatusBufferTooSmall;
    if (key->mode == AesChainingMode::Cbc && (!iv || iv_len < 16)) return kStatusInvalidParameter;

    uint8_t state_iv[16]{};
    if (key->mode == AesChainingMode::Cbc)
    {
        for (int i = 0; i < 16; ++i) state_iv[i] = iv[i];
    }

    int32_t pos = 0;
    while (pos < input_len)
    {
        uint8_t cipher[16];
        for (int i = 0; i < 16; ++i) cipher[i] = input[pos + i];
        uint8_t dec[16];
        aes_decrypt_block(key, cipher, dec);
        if (key->mode == AesChainingMode::Cbc)
        {
            for (int i = 0; i < 16; ++i)
            {
                output[pos + i] = static_cast<uint8_t>(dec[i] ^ state_iv[i]);
                state_iv[i] = cipher[i];
            }
        }
        else
        {
            for (int i = 0; i < 16; ++i) output[pos + i] = dec[i];
        }
        pos += 16;
    }
    if (key->mode == AesChainingMode::Cbc)
    {
        for (int i = 0; i < 16; ++i) iv[i] = state_iv[i];
    }

    if (block_padding)
    {
        if (input_len == 0) return kStatusInvalidParameter;
        uint8_t pad = output[input_len - 1];
        if (pad == 0 || pad > 16) return kStatusInvalidParameter;
        for (int i = 0; i < pad; ++i)
        {
            if (output[input_len - 1 - i] != pad) return kStatusInvalidParameter;
        }
        *result_len = input_len - pad;
    }
    else
    {
        *result_len = input_len;
    }
    return kStatusSuccess;
}

} // namespace platform
} // namespace leanclr
