#pragma once
#include <stdint.h>

// Apple arm64_32 also defines __aarch64__, but uses a different pointer ABI.
#if (defined(_WIN32) && defined(_M_X64)) || (defined(__ANDROID__) && defined(__x86_64__)) ||                    \
    ((defined(__ANDROID__) || defined(__APPLE__)) && defined(__aarch64__) && UINTPTR_MAX == UINT64_MAX) ||      \
    (defined(LEANCLR_EXECUTION_FULL) && defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))) || \
    (defined(__EMSCRIPTEN__) && UINTPTR_MAX == UINT32_MAX) || (defined(LEANCLR_CALLI_ABI_PROBE) && LEANCLR_CALLI_ABI_PROBE)
#define LEANCLR_HAS_NATIVE_CALLI 1
#else
#define LEANCLR_HAS_NATIVE_CALLI 0
#endif
