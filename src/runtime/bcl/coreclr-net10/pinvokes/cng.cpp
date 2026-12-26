#include "coreclr_qcall.h"
#include "vm/pinvoke.h"
#include "interp/eval_stack_op.h"
#include "3rd/bearssl/inc/bearssl_hmac.h"
#include "3rd/bearssl/inc/bearssl_block.h"
#include <cstring>
#include <new>
#include <utility>
#if defined(LEANCLR_EXECUTION_FULL)
#include <mutex>
#endif

namespace leanclr::pinvokes
{
namespace
{
using Handle = uintptr_t;
using Status = uint32_t;
using Byte = uint8_t;
using Text = const uint16_t*;
constexpr Status invalid = 0xc000000d, unsupported = 0xc00000bb, small = 0xc0000023, no_memory = 0xc0000017, bad_handle = 0xc0000008;

bool equals(Text text, const char* name)
{
    if (!text)
        return false;
    while (*name && *text == static_cast<unsigned char>(*name))
    {
        ++name;
        ++text;
    }
    return !*text && !*name;
}

void erase(void* data, size_t n)
{
    auto* p = static_cast<volatile Byte*>(data);
    while (n--)
        *p++ = 0;
}

struct Algorithm
{
    const br_hash_class* digest = nullptr;
    bool keyed = false;
    bool aes = false;
    bool ecb = false;
};

struct Hash
{
    Algorithm alg;
    bool reusable = false, done = false;
    br_hmac_key_context key;

    union
    {
        br_hash_compat_context hash;
        br_hmac_context mac;
    };

    void reset()
    {
        if (alg.keyed)
            br_hmac_init(&mac, &key, 0);
        else
            alg.digest->init(&hash.vtable);
    }

    void update(const Byte* input, int size)
    {
        if (!size)
            return;
        if (alg.keyed)
            br_hmac_update(&mac, input, size);
        else
            alg.digest->update(&hash.vtable, input, size);
    }

    Status finish(Byte* out, int size)
    {
        if (!out || done || size != int(((alg.digest->desc >> BR_HASHDESC_OUT_OFF) & BR_HASHDESC_OUT_MASK)))
            return invalid;
        if (alg.keyed)
            br_hmac_out(&mac, out);
        else
            alg.digest->out(&hash.vtable, out);
        if (reusable)
            reset();
        else
            done = true;
        return 0;
    }

    ~Hash()
    {
        erase(this, sizeof(*this));
    }
};

struct Key
{
    Byte bytes[32];
    int size;
    bool ecb;

    ~Key()
    {
        erase(bytes, sizeof(bytes));
    }
};

// Opaque IDs prevent dereferencing invalid, stale or wrong-kind handles.
// The table owns contexts until their SafeHandle releases them.
#if defined(LEANCLR_EXECUTION_FULL)
std::mutex handle_mutex;
#define CNG_LOCK std::lock_guard<std::mutex> lock(handle_mutex)
#else
#define CNG_LOCK ((void)0)
#endif
Handle next_id = 0x10000;

template <typename T>
struct Handles
{
    struct Node
    {
        Node* next;
        Handle id;
        T value;
    };

    Node* head = nullptr;

    T* get(Handle id)
    {
        for (Node* n = head; n; n = n->next)
            if (n->id == id)
                return &n->value;
        return nullptr;
    }

    T* create(Handle* out)
    {
        auto* n = new (std::nothrow) Node{};
        if (!n)
            return nullptr;
        n->next = head;
        n->id = next_id;
        next_id += 2;
        head = n;
        *out = n->id;
        return &n->value;
    }

    Status destroy(Handle h)
    {
        for (Node** p = &head; *p; p = &(*p)->next)
        {
            if ((*p)->id == h)
            {
                Node* n = *p;
                *p = n->next;
                delete n;
                return 0;
            }
        }
        return bad_handle;
    }

    ~Handles()
    {
        while (head)
            destroy(head->id);
    }
};

Handles<Hash> hashes;
Handles<Algorithm> providers;
Handles<Key> keys;

struct Digest
{
    Handle id;
    const char* name;
    const br_hash_class* vtable;
};

constexpr Digest digests[] = {{0x21, "MD5", &br_md5_vtable},
                              {0x31, "SHA1", &br_sha1_vtable},
                              {0x41, "SHA256", &br_sha256_vtable},
                              {0x51, "SHA384", &br_sha384_vtable},
                              {0x61, "SHA512", &br_sha512_vtable}};

Algorithm resolve(Handle id)
{
    for (auto& d : digests)
        if (id == d.id || id == d.id + 0x70)
            return {d.vtable, id != d.id};
    if (id == 0x1a1 || id == 0x1b1)
        return {nullptr, false, true, id == 0x1b1};
    if (auto* a = providers.get(id))
        return *a;
    return {};
}

Status open_provider(Handle* out, Text name, Text provider, uint32_t flags)
{
    if (!out || !name)
        return invalid;
    if (provider || (flags & ~0x28u))
        return unsupported;
    Algorithm alg;
    for (auto& d : digests)
        if (equals(name, d.name))
            alg = {d.vtable, !!(flags & 8)};
    if (equals(name, "AES") && !flags)
        alg.aes = true;
    if (!alg.digest && !alg.aes)
        return unsupported;
    CNG_LOCK;
    auto* p = providers.create(out);
    if (!p)
        return no_memory;
    *p = alg;
    return 0;
}

Status close_provider(Handle h, int flags)
{
    CNG_LOCK;
    return flags ? invalid : providers.destroy(h);
}

Status get_property(Handle h, Text name, Byte* output, int size, int* written, int flags)
{
    if (!written || flags || size < 0)
        return invalid;
    CNG_LOCK;
    auto alg = resolve(h);
    if (auto* hash = hashes.get(h))
        alg = hash->alg;
    if (keys.get(h))
        alg.aes = true;
    if (!alg.digest && !alg.aes)
        return bad_handle;
    uint32_t result;
    if (alg.digest && equals(name, "HashDigestLength"))
        result = ((alg.digest->desc >> BR_HASHDESC_OUT_OFF) & BR_HASHDESC_OUT_MASK);
    else if (alg.aes && equals(name, "BlockLength"))
        result = 16;
    else if (equals(name, "ObjectLength"))
        result = 0;
    else
        return unsupported;
    *written = 4;
    if (!output)
        return 0;
    if (size < 4)
        return small;
    std::memcpy(output, &result, 4);
    return 0;
}

Status init_hash(Hash& hash, Algorithm alg, const Byte* key, int size, bool reusable)
{
    if (!alg.digest)
        return unsupported;
    if (size < 0 || (size && (!key || !alg.keyed)))
        return invalid;
    hash.alg = alg;
    hash.reusable = reusable;
    if (alg.keyed)
    {
        const Byte empty = 0;
        br_hmac_key_init(&hash.key, alg.digest, key ? key : &empty, size);
    }
    hash.reset();
    return 0;
}

Status one_shot(Handle h, const Byte* key, int n, const Byte* input, int len, Byte* out, int size)
{
    if (len < 0 || (!input && len))
        return invalid;
    Algorithm alg;
    {
        CNG_LOCK;
        alg = resolve(h);
    }
    Hash hash{};
    if (auto error = init_hash(hash, alg, key, n, false))
        return error;
    hash.update(input, len);
    return hash.finish(out, size);
}

Status create_hash(Handle h, Handle* out, void* object, int capacity, const Byte* key, int n, int flags)
{
    if (!out || object || capacity || (flags & ~0x20))
        return invalid;
    CNG_LOCK;
    auto alg = resolve(h);
    Handle id;
    auto* hash = hashes.create(&id);
    if (!hash)
        return no_memory;
    if (auto error = init_hash(*hash, alg, key, n, flags != 0))
    {
        hashes.destroy(id);
        return error;
    }
    *out = id;
    return 0;
}

Status update_hash(Handle h, const Byte* input, int size, int flags)
{
    if (flags || size < 0 || (!input && size))
        return invalid;
    CNG_LOCK;
    auto* hash = hashes.get(h);
    if (!hash || hash->done)
        return bad_handle;
    hash->update(input, size);
    return 0;
}

Status finish_hash(Handle h, Byte* out, int size, int flags)
{
    CNG_LOCK;
    auto* hash = hashes.get(h);
    if (!hash || flags)
        return invalid;
    return hash->finish(out, size);
}

Status destroy_hash(Handle h)
{
    CNG_LOCK;
    return hashes.destroy(h);
}
template <auto F>
struct Call;

template <typename... A, Status (*F)(A...)>
struct Call<F>
{
    template <size_t... I>
    static Status invoke(const interp::RtStackObject* args, std::index_sequence<I...>)
    {
        return F(interp::EvalStackOp::get_param<A>(args, I)...);
    }

    static RtResultVoid run(metadata::RtManagedMethodPointer, const metadata::RtMethodInfo* method, const interp::RtStackObject* args,
                            interp::RtStackObject* ret) noexcept
    {
        auto result = method->parameter_count == sizeof...(A) ? invoke(args, std::index_sequence_for<A...>{}) : invalid;
        interp::EvalStackOp::set_return(ret, result);
        RET_VOID_OK();
    }
};
} // namespace

void register_cng_imports() noexcept
{
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptOpenAlgorithmProvider#4", nullptr, Call<open_provider>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptCloseAlgorithmProvider#2", nullptr, Call<close_provider>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptGetProperty#6", nullptr, Call<get_property>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptHash#7", nullptr, Call<one_shot>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptCreateHash#7", nullptr, Call<create_hash>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptHashData#4", nullptr, Call<update_hash>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptFinishHash#4", nullptr, Call<finish_hash>::run);
    vm::PInvokes::register_pinvoke("@bcrypt!BCryptDestroyHash#1", nullptr, Call<destroy_hash>::run);
}
} // namespace leanclr::pinvokes
