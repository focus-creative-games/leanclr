#pragma once
#include <cstdint>

namespace leanclr::platform::socket_async
{
struct Buffer
{
    uint32_t length;
    char* data;
};

// Addresses use the pinned Windows CoreLib layout at this boundary.
int connect(int fd, const void* address, int size, unsigned* transferred, uintptr_t* overlapped);
int accept(int fd, int target, void* buffer, int local_size, int peer_size, unsigned* transferred, uintptr_t* overlapped);
int accept_sync(int fd, void* address, unsigned* size);
int set_nonblocking(int fd, unsigned* setting);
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
