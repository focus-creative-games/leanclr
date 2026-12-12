#pragma once
#include <cstdint>

namespace leanclr::platform::socket_async
{
struct Buffer
{
    uint32_t length;
    char* data;
};

bool bind(int fd, intptr_t port, uintptr_t key);
int modes(intptr_t fd, int flags);
int read(intptr_t fd, const Buffer* buffers, unsigned count, unsigned* bytes, unsigned* flags, uintptr_t* overlapped, intptr_t callback);
int write(intptr_t fd, const Buffer* buffers, unsigned count, unsigned* bytes, unsigned flags, uintptr_t* overlapped, intptr_t callback);
int cancel(intptr_t fd, uintptr_t* overlapped);
int result(intptr_t fd, uintptr_t* overlapped, unsigned* bytes, int wait, unsigned* flags);
uint32_t dos_error(int status);
void closing(int fd);
void shutdown();
} // namespace leanclr::platform::socket_async
