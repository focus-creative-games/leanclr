#pragma once

#include "core/rt_base.h"

namespace leanclr
{
namespace platform
{
class Bcrypt
{
  public:
    static void gen_random(intptr_t algo_handle, uint8_t* buffer, int32_t length, int32_t flags);
    static int32_t hash(uintptr_t algo_handle, const uint8_t* secret, int32_t secret_len, const uint8_t* input, int32_t input_len, uint8_t* output,
                        int32_t output_len);
    static int32_t open_algorithm_provider(intptr_t* algo_handle, const Utf16Char* alg_id, const Utf16Char* implementation, uint32_t flags);
    static int32_t close_algorithm_provider(intptr_t algo_handle, uint32_t flags);
    static int32_t create_hash(uintptr_t algo_handle, intptr_t* hash_handle, void* hash_object, int32_t hash_object_len, const uint8_t* secret,
                               int32_t secret_len, uint32_t flags);
    static int32_t hash_data(intptr_t hash_handle, const uint8_t* input, int32_t input_len, uint32_t flags);
    static int32_t finish_hash(intptr_t hash_handle, uint8_t* output, int32_t output_len, uint32_t flags);
    static int32_t destroy_hash(intptr_t hash_handle);
    static int32_t get_property(intptr_t object_handle, const Utf16Char* property_name, uint8_t* output, int32_t output_len, int32_t* result_len,
                                uint32_t flags);
    static int32_t set_property(intptr_t object_handle, const Utf16Char* property_name, const void* input, int32_t input_len, uint32_t flags);
    static int32_t generate_symmetric_key(uintptr_t algo_handle, intptr_t* key_handle, void* key_object, int32_t key_object_len, const uint8_t* secret,
                                          int32_t secret_len, uint32_t flags);
    static int32_t import_key(intptr_t algo_handle, intptr_t import_key_handle, const Utf16Char* blob_type, intptr_t* key_handle, void* key_object,
                              int32_t key_object_len, const uint8_t* input, int32_t input_len, uint32_t flags);
    static int32_t destroy_key(intptr_t key_handle);
    static int32_t encrypt(intptr_t key_handle, const uint8_t* input, int32_t input_len, void* padding_info, uint8_t* iv, int32_t iv_len, uint8_t* output,
                           int32_t output_len, int32_t* result_len, uint32_t flags);
    static int32_t decrypt(intptr_t key_handle, const uint8_t* input, int32_t input_len, void* padding_info, uint8_t* iv, int32_t iv_len, uint8_t* output,
                           int32_t output_len, int32_t* result_len, uint32_t flags);
};
} // namespace platform
} // namespace leanclr