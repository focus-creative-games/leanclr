#include <ctime>
#include "bcl/coreclr-net10/managed_layouts.h"
#include "kernel32.h"
#include <chrono>
#if defined(LEANCLR_EXECUTION_FULL)
#include "event_wait.h"
#include "completion_port.h"
#include "vm/execution.h"
#include "vm/rt_thread.h"
#include <algorithm>
#endif

#ifdef LEANCLR_PLATFORM_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#if defined(LEANCLR_EXECUTION_FULL)
#include <winternl.h>
#endif
#endif

#include "build_config.h"
#include "platform/rt_event.h"
#include "platform/rt_file.h"
#include "platform/rt_io_error_internal.h"
#include "platform/rt_path.h"
#include "platform/rt_sys.h"
#include "platform/rt_time.h"
#include "utils/rt_vector.h"
#include "utils/string_builder.h"
#include "utils/string_util.h"
#include "vm/rt_string.h"

#include <cstring>

#ifndef LEANCLR_PLATFORM_WIN
#include <errno.h>
#include <fcntl.h>
#if defined(LEANCLR_EXECUTION_FULL)
#include <dirent.h>
#include <fnmatch.h>
#endif
#include <cstdlib>
#include <sys/stat.h>
#if defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
#include <sys/syscall.h>
#endif
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#endif

namespace leanclr
{
namespace platform
{

#ifndef LEANCLR_PLATFORM_WIN
namespace
{

constexpr intptr_t kInvalidHandle = static_cast<intptr_t>(-1);
constexpr int32_t kErrorInvalidHandle = 6;
constexpr int32_t kErrorInvalidParameter = 87;
constexpr int32_t kErrorCallNotImplemented = 120;
constexpr uint32_t kFileAttributeReadOnly = 0x00000001u;
constexpr uint32_t kFileAttributeHidden = 0x00000002u;
constexpr uint32_t kFileAttributeDirectory = 0x00000010u;
constexpr uint32_t kFileAttributeNormal = 0x00000080u;
constexpr uint32_t kGenericRead = 0x80000000u;
constexpr uint32_t kGenericWrite = 0x40000000u;
constexpr uint32_t kFileReadData = 0x00000001u;
constexpr uint32_t kFileWriteData = 0x00000002u;
constexpr uint32_t kFileAppendData = 0x00000004u;
constexpr uint32_t kCopyFileFailIfExists = 0x00000001u;
constexpr uint32_t kMoveFileReplaceExisting = 0x00000001u;
constexpr uint32_t kMoveFileCopyAllowed = 0x00000002u;
constexpr uint32_t kMoveFileDelayUntilReboot = 0x00000004u;
constexpr int32_t kFileBasicInfoClass = 0;
constexpr int32_t kFileStandardInfoClass = 1;
constexpr int32_t kFileDispositionInfoClass = 4;
constexpr int32_t kFileEndOfFileInfoClass = 6;
constexpr int32_t kFileAttributeTagInfoClass = 9;

struct Win32FileTime
{
    uint32_t LowDateTime;
    uint32_t HighDateTime;
};

struct Win32FileAttributeData
{
    uint32_t FileAttributes;
    Win32FileTime CreationTime;
    Win32FileTime LastAccessTime;
    Win32FileTime LastWriteTime;
    uint32_t FileSizeHigh;
    uint32_t FileSizeLow;
};

struct ByHandleFileInformation
{
    uint32_t FileAttributes;
    Win32FileTime CreationTime;
    Win32FileTime LastAccessTime;
    Win32FileTime LastWriteTime;
    uint32_t VolumeSerialNumber;
    uint32_t FileSizeHigh;
    uint32_t FileSizeLow;
    uint32_t NumberOfLinks;
    uint32_t FileIndexHigh;
    uint32_t FileIndexLow;
};

struct FileBasicInfo
{
    int64_t CreationTime;
    int64_t LastAccessTime;
    int64_t LastWriteTime;
    int64_t ChangeTime;
    uint32_t FileAttributes;
    uint32_t Reserved;
};

struct FileStandardInfo
{
    int64_t AllocationSize;
    int64_t EndOfFile;
    uint32_t NumberOfLinks;
    uint8_t DeletePending;
    uint8_t Directory;
    uint16_t Reserved;
};

struct FileAttributeTagInfo
{
    uint32_t FileAttributes;
    uint32_t ReparseTag;
};

struct FileDispositionInfo
{
    uint8_t DeleteFile;
};

struct FileEndOfFileInfo
{
    int64_t EndOfFile;
};

#if !defined(LEANCLR_EXECUTION_FULL)
utils::Vector<intptr_t>& kernel32_event_handles()
{
    static utils::Vector<intptr_t> handles;
    return handles;
}

void register_kernel32_event_handle(intptr_t handle)
{
    if (handle != 0)
    {
        kernel32_event_handles().push_back(handle);
    }
}

bool close_registered_kernel32_event_handle(intptr_t handle)
{
    auto& handles = kernel32_event_handles();
    for (auto it = handles.begin(); it != handles.end(); ++it)
    {
        if (*it == handle)
        {
            handles.erase(it);
            delete reinterpret_cast<EventHandle*>(handle);
            return true;
        }
    }
    return false;
}

#endif
void set_last_error_from_errno(int err)
{
    RtSys::set_last_win32_error(os::io_error_internal::errno_to_io_error(err));
}

bool utf16_path_to_utf8(const Utf16Char* path, utils::Utf8StringBuilder& utf8)
{
    if (path == nullptr)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    utf8.append_utf16_str(path, static_cast<size_t>(utils::StringUtil::get_utf16chars_length(path)));
#if defined(LEANCLR_EXECUTION_FULL)
    // The Windows-flavor CoreLib joins paths with backslashes even on POSIX.
    std::replace(utf8.get_mut_chars(), utf8.get_mut_chars() + utf8.length(), '\\', '/');
#endif
    utf8.sure_null_terminator_but_not_append();
    return true;
}

bool rt_string_path_to_utf8(vm::RtString* path, utils::Utf8StringBuilder& utf8)
{
    return utf16_path_to_utf8(path != nullptr ? vm::String::get_chars_ptr(path) : nullptr, utf8);
}

uint32_t copy_utf16_to_kernel32_buffer(const Utf16Char* chars, uint32_t length, uint32_t buffer_length, Utf16Char* buffer)
{
    if (buffer == nullptr || buffer_length <= length)
    {
        return length + 1;
    }
    if (length > 0)
    {
        std::memcpy(buffer, chars, static_cast<size_t>(length) * sizeof(Utf16Char));
    }
    buffer[length] = 0;
    return length;
}

int64_t unix_time_to_file_time(int64_t seconds, int64_t nanoseconds)
{
    constexpr int64_t unix_epoch_as_file_time = 116444736000000000LL;
    constexpr int64_t ticks_per_second = 10000000LL;
    return unix_epoch_as_file_time + seconds * ticks_per_second + nanoseconds / 100;
}

int64_t stat_atime_nsec(const struct stat& st)
{
#if defined(__APPLE__)
    return static_cast<int64_t>(st.st_atimespec.tv_nsec);
#elif defined(__linux__) || defined(__ANDROID__)
    return static_cast<int64_t>(st.st_atim.tv_nsec);
#else
    (void)st;
    return 0;
#endif
}

int64_t stat_mtime_nsec(const struct stat& st)
{
#if defined(__APPLE__)
    return static_cast<int64_t>(st.st_mtimespec.tv_nsec);
#elif defined(__linux__) || defined(__ANDROID__)
    return static_cast<int64_t>(st.st_mtim.tv_nsec);
#else
    (void)st;
    return 0;
#endif
}

int64_t stat_ctime_nsec(const struct stat& st)
{
#if defined(__APPLE__)
    return static_cast<int64_t>(st.st_ctimespec.tv_nsec);
#elif defined(__linux__) || defined(__ANDROID__)
    return static_cast<int64_t>(st.st_ctim.tv_nsec);
#else
    (void)st;
    return 0;
#endif
}

int64_t stat_birth_time(const struct stat& st)
{
#if defined(__APPLE__)
    return unix_time_to_file_time(static_cast<int64_t>(st.st_birthtimespec.tv_sec), static_cast<int64_t>(st.st_birthtimespec.tv_nsec));
#else
    return unix_time_to_file_time(static_cast<int64_t>(st.st_ctime), stat_ctime_nsec(st));
#endif
}

int64_t stat_access_time(const struct stat& st)
{
    return unix_time_to_file_time(static_cast<int64_t>(st.st_atime), stat_atime_nsec(st));
}

int64_t stat_write_time(const struct stat& st)
{
    return unix_time_to_file_time(static_cast<int64_t>(st.st_mtime), stat_mtime_nsec(st));
}

int64_t stat_change_time(const struct stat& st)
{
    return unix_time_to_file_time(static_cast<int64_t>(st.st_ctime), stat_ctime_nsec(st));
}

timespec file_time_to_timespec(int64_t file_time)
{
    constexpr int64_t unix_epoch_as_file_time = 116444736000000000LL;
    constexpr int64_t ticks_per_second = 10000000LL;
    int64_t unix_ticks = file_time - unix_epoch_as_file_time;
    timespec ts{};
    ts.tv_sec = static_cast<time_t>(unix_ticks / ticks_per_second);
    ts.tv_nsec = static_cast<long>((unix_ticks % ticks_per_second) * 100);
    if (ts.tv_nsec < 0)
    {
        ts.tv_nsec += 1000000000L;
        --ts.tv_sec;
    }
    return ts;
}

timeval file_time_to_timeval(int64_t file_time)
{
    timespec ts = file_time_to_timespec(file_time);
    timeval tv{};
    tv.tv_sec = ts.tv_sec;
    tv.tv_usec = static_cast<suseconds_t>(ts.tv_nsec / 1000);
    return tv;
}

bool get_current_directory_utf8(utils::Utf8StringBuilder& cwd)
{
    size_t capacity = 256;
    for (;;)
    {
        char* buffer = static_cast<char*>(std::malloc(capacity));
        if (buffer == nullptr)
        {
            RtSys::set_last_win32_error(kErrorCallNotImplemented);
            return false;
        }
        if (::getcwd(buffer, capacity) != nullptr)
        {
            cwd.append_cstr(buffer);
            std::free(buffer);
            return true;
        }
        int err = errno;
        std::free(buffer);
        if (err != ERANGE)
        {
            set_last_error_from_errno(err);
            return false;
        }
        capacity *= 2;
    }
}

void write_file_time(Win32FileTime& dest, int64_t value)
{
    uint64_t ticks = static_cast<uint64_t>(value);
    dest.LowDateTime = static_cast<uint32_t>(ticks & 0xFFFFFFFFu);
    dest.HighDateTime = static_cast<uint32_t>(ticks >> 32);
}

uint32_t high_u32(uint64_t value)
{
    return static_cast<uint32_t>(value >> 32);
}

uint32_t low_u32(uint64_t value)
{
    return static_cast<uint32_t>(value & 0xFFFFFFFFu);
}

uint32_t attributes_from_stat(const struct stat& st, const char* path)
{
    uint32_t attributes = 0;
    if (S_ISDIR(st.st_mode))
    {
        attributes |= kFileAttributeDirectory;
    }
    if ((st.st_mode & S_IWUSR) == 0)
    {
        attributes |= kFileAttributeReadOnly;
    }
    if (path != nullptr)
    {
        const char* name = std::strrchr(path, '/');
        name = name != nullptr ? name + 1 : path;
        if (name[0] == '.' && name[1] != '\0')
        {
            attributes |= kFileAttributeHidden;
        }
    }
    return attributes != 0 ? attributes : kFileAttributeNormal;
}

void fill_attribute_data(const struct stat& st, const char* path, Win32FileAttributeData& data)
{
    std::memset(&data, 0, sizeof(data));
    data.FileAttributes = attributes_from_stat(st, path);
    write_file_time(data.CreationTime, stat_birth_time(st));
    write_file_time(data.LastAccessTime, stat_access_time(st));
    write_file_time(data.LastWriteTime, stat_write_time(st));
    uint64_t size = static_cast<uint64_t>(st.st_size);
    data.FileSizeHigh = high_u32(size);
    data.FileSizeLow = low_u32(size);
}

void fill_handle_information(const struct stat& st, ByHandleFileInformation& data)
{
    std::memset(&data, 0, sizeof(data));
    data.FileAttributes = attributes_from_stat(st, nullptr);
    write_file_time(data.CreationTime, stat_birth_time(st));
    write_file_time(data.LastAccessTime, stat_access_time(st));
    write_file_time(data.LastWriteTime, stat_write_time(st));
    uint64_t size = static_cast<uint64_t>(st.st_size);
    data.FileSizeHigh = high_u32(size);
    data.FileSizeLow = low_u32(size);
    data.VolumeSerialNumber = low_u32(static_cast<uint64_t>(st.st_dev));
    data.NumberOfLinks = static_cast<uint32_t>(st.st_nlink);
    uint64_t inode = static_cast<uint64_t>(st.st_ino);
    data.FileIndexHigh = high_u32(inode);
    data.FileIndexLow = low_u32(inode);
}

int32_t file_access_from_desired_access(int32_t desired_access)
{
    uint32_t access = static_cast<uint32_t>(desired_access);
    bool read = (access & (kGenericRead | kFileReadData)) != 0;
    bool write = (access & (kGenericWrite | kFileWriteData | kFileAppendData)) != 0;
    if (read && write)
    {
        return 3; // System.IO.FileAccess.ReadWrite
    }
    return write ? 2 : 1; // System.IO.FileAccess.Write / Read
}

template <typename T>
bool write_sized_file_info(void* buffer, uint32_t buffer_size, const T& value)
{
    if (buffer == nullptr || buffer_size < sizeof(T))
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    std::memcpy(buffer, &value, sizeof(T));
    RtSys::set_last_win32_error(0);
    return true;
}

bool copy_file_contents(const char* src, const char* dst, uint32_t flags)
{
    int input = -1;
    int output = -1;
    bool ok = false;
    int out_flags = O_WRONLY | O_CREAT | O_TRUNC;

    input = ::open(src, O_RDONLY);
    if (input < 0)
    {
        set_last_error_from_errno(errno);
        goto done;
    }

    if ((flags & kCopyFileFailIfExists) != 0)
    {
        out_flags |= O_EXCL;
    }
    output = ::open(dst, out_flags, 0666);
    if (output < 0)
    {
        set_last_error_from_errno(errno);
        goto done;
    }

    for (;;)
    {
        uint8_t buffer[32768];
        ssize_t read_count;
        do
        {
            read_count = ::read(input, buffer, sizeof(buffer));
        } while (read_count < 0 && errno == EINTR);
        if (read_count < 0)
        {
            set_last_error_from_errno(errno);
            goto done;
        }
        if (read_count == 0)
        {
            break;
        }

        ssize_t written = 0;
        while (written < read_count)
        {
            ssize_t write_count = ::write(output, buffer + written, static_cast<size_t>(read_count - written));
            if (write_count < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                set_last_error_from_errno(errno);
                goto done;
            }
            written += write_count;
        }
    }

    ok = true;
    RtSys::set_last_win32_error(0);

done:
    if (output >= 0)
    {
        int close_result;
        do
        {
            close_result = ::close(output);
        } while (close_result != 0 && errno == EINTR);
        if (close_result != 0 && ok)
        {
            set_last_error_from_errno(errno);
            ok = false;
        }
    }
    if (input >= 0)
    {
        int close_result;
        do
        {
            close_result = ::close(input);
        } while (close_result != 0 && errno == EINTR);
        if (close_result != 0 && ok)
        {
            set_last_error_from_errno(errno);
            ok = false;
        }
    }
    if (!ok)
    {
        (void)::unlink(dst);
    }
    return ok;
}

bool set_file_times_by_handle(int fd, const FileBasicInfo& info)
{
    struct stat st;
    if (::fstat(fd, &st) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }

    timeval times[2];
    times[0] = info.LastAccessTime > 0 ? file_time_to_timeval(info.LastAccessTime) : file_time_to_timeval(stat_access_time(st));
    times[1] = info.LastWriteTime > 0 ? file_time_to_timeval(info.LastWriteTime) : file_time_to_timeval(stat_write_time(st));
#if defined(__ANDROID__)
    const timespec precise_times[2] = {{times[0].tv_sec, static_cast<long>(times[0].tv_usec) * 1000},
                                       {times[1].tv_sec, static_cast<long>(times[1].tv_usec) * 1000}};
    if (::futimens(fd, precise_times) != 0)
#else
    if (::futimes(fd, times) != 0)
#endif
    {
        set_last_error_from_errno(errno);
        return false;
    }

    mode_t mode = st.st_mode;
    if ((info.FileAttributes & kFileAttributeReadOnly) != 0)
    {
        mode &= static_cast<mode_t>(~(S_IWUSR | S_IWGRP | S_IWOTH));
    }
    else if (info.FileAttributes != 0)
    {
        mode |= S_IWUSR;
    }
    if (mode != st.st_mode && ::fchmod(fd, mode) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    RtSys::set_last_win32_error(0);
    return true;
}

} // namespace
#endif

int32_t Kernel32::get_console_cp()
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<int32_t>(::GetConsoleCP());
#else
    // Portable standard streams use UTF-8 bytes.
    return 65001;
#endif
}

int32_t Kernel32::get_console_output_cp()
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<int32_t>(::GetConsoleOutputCP());
#else
    // Portable standard streams use UTF-8 bytes.
    return 65001;
#endif
}

#if defined(LEANCLR_EXECUTION_FULL)
bool Kernel32::query_unbiased_interrupt_time(uint64_t* ticks)
{
    if (!ticks)
        return false;
#ifdef LEANCLR_PLATFORM_WIN
    return ::QueryUnbiasedInterruptTime(ticks) != 0;
#else
    timespec now{};
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return false;
    *ticks = static_cast<uint64_t>(now.tv_sec) * 10000000 + now.tv_nsec / 100;
    return true;
#endif
}
#endif

#if defined(LEANCLR_EXECUTION_FULL) && !defined(LEANCLR_PLATFORM_WIN)
bool Kernel32::query_performance_frequency(int64_t* frequency)
{
    if (!frequency)
        return false;
    *frequency = 1000000000;
    return true;
}

bool Kernel32::query_performance_counter(int64_t* counter)
{
    if (!counter)
        return false;
    *counter = os::Time::get_current_time_nanos();
    return true;
}
#endif

bool Kernel32::create_directory_private(vm::RtString* path, void* security_attributes)
{
    return create_directory_private((path ? vm::String::get_chars_ptr(path) : nullptr), security_attributes);
}

bool Kernel32::remove_directory_private(vm::RtString* path)
{
    return remove_directory_private((path ? vm::String::get_chars_ptr(path) : nullptr));
}

bool Kernel32::move_file_ex_private(vm::RtString* src, vm::RtString* dst, uint32_t flags)
{
    return move_file_ex_private((src ? vm::String::get_chars_ptr(src) : nullptr), (dst ? vm::String::get_chars_ptr(dst) : nullptr), flags);
}

#if defined(LEANCLR_EXECUTION_FULL)
namespace
{
template <bool Write>
bool transfer_file(intptr_t handle, void* buffer, uint32_t size, uint32_t* transferred, void* overlapped)
{
#ifdef LEANCLR_PLATFORM_WIN
    DWORD bytes = 0;
    BOOL ok;
    if constexpr (Write)
        ok = ::WriteFile(reinterpret_cast<HANDLE>(handle), buffer, size, transferred ? &bytes : nullptr, static_cast<OVERLAPPED*>(overlapped));
    else
        ok = ::ReadFile(reinterpret_cast<HANDLE>(handle), buffer, size, transferred ? &bytes : nullptr, static_cast<OVERLAPPED*>(overlapped));
    if (transferred)
        *transferred = bytes;
    return ok != 0;
#else
    // The CoreLib OVERLAPPED has two pointer-sized status fields followed by
    // the little-endian 64-bit file offset. Never move a shared descriptor's cursor.
    uint64_t position = 0;
    if (overlapped)
        std::memcpy(&position, static_cast<uint8_t*>(overlapped) + 2 * sizeof(uintptr_t), sizeof(position));
    ssize_t result;
    do
    {
        if constexpr (Write)
            result =
                overlapped ? ::pwrite(static_cast<int>(handle), buffer, size, static_cast<off_t>(position)) : ::write(static_cast<int>(handle), buffer, size);
        else
            result =
                overlapped ? ::pread(static_cast<int>(handle), buffer, size, static_cast<off_t>(position)) : ::read(static_cast<int>(handle), buffer, size);
    } while (result < 0 && errno == EINTR);
    if (transferred)
        *transferred = result < 0 ? 0 : static_cast<uint32_t>(result);
    if (result < 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    if (overlapped)
    {
        const uintptr_t status[2] = {0, static_cast<uintptr_t>(result)};
        std::memcpy(overlapped, status, sizeof(status));
    }
    return true;
#endif
}
} // namespace

bool Kernel32::read_file(intptr_t handle, void* buffer, uint32_t size, uint32_t* transferred, void* overlapped)
{
    return transfer_file<false>(handle, buffer, size, transferred, overlapped);
}

bool Kernel32::write_file(intptr_t handle, void* buffer, uint32_t size, uint32_t* transferred, void* overlapped)
{
    return transfer_file<true>(handle, buffer, size, transferred, overlapped);
}

bool Kernel32::flush_file_buffers(intptr_t handle)
{
    int error = 0;
    {
        vm::NativeWaitScope native;
#ifdef LEANCLR_PLATFORM_WIN
        if (!::FlushFileBuffers(reinterpret_cast<HANDLE>(handle)))
            error = static_cast<int>(::GetLastError());
#else
        int result;
        do
            result = ::fsync(static_cast<int>(handle));
        while (result == -1 && errno == EINTR);
        if (result == -1)
            error = errno;
#endif
    }
#ifdef LEANCLR_PLATFORM_WIN
    if (error)
        ::SetLastError(static_cast<DWORD>(error));
#else
    if (error)
        set_last_error_from_errno(error);
#endif
    return error == 0;
}

#ifdef LEANCLR_PLATFORM_WIN
int32_t Kernel32::query_directory(intptr_t file, intptr_t event, intptr_t apc, void* context, void* status, void* buffer, uint32_t length, int32_t info_class,
                                  uint8_t single, void* pattern, uint8_t restart)
{
    using Query =
        NTSTATUS(NTAPI*)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS, BOOLEAN, PUNICODE_STRING, BOOLEAN);
    static const auto query = reinterpret_cast<Query>(::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryDirectoryFile"));
    if (!query)
        return static_cast<int32_t>(0xc0000002); // STATUS_NOT_IMPLEMENTED
    return query(reinterpret_cast<HANDLE>(file), reinterpret_cast<HANDLE>(event), reinterpret_cast<PIO_APC_ROUTINE>(apc), context,
                 static_cast<PIO_STATUS_BLOCK>(status), buffer, length, static_cast<FILE_INFORMATION_CLASS>(info_class), single,
                 static_cast<PUNICODE_STRING>(pattern), restart);
}

intptr_t Kernel32::find_first(const Utf16Char* path, int level, void* data, int operation, intptr_t filter, int flags)
{
    return reinterpret_cast<intptr_t>(::FindFirstFileExW(reinterpret_cast<LPCWSTR>(path), static_cast<FINDEX_INFO_LEVELS>(level), data,
                                                         static_cast<FINDEX_SEARCH_OPS>(operation), reinterpret_cast<void*>(filter), flags));
}

bool Kernel32::find_next(intptr_t handle, void* data)
{
    return ::FindNextFileW(reinterpret_cast<HANDLE>(handle), static_cast<WIN32_FIND_DATAW*>(data)) != 0;
}

bool Kernel32::find_close(intptr_t handle)
{
    return ::FindClose(reinterpret_cast<HANDLE>(handle)) != 0;
}
#else
namespace
{
struct FindState
{
    DIR* directory;
    char* pattern;
};

struct FindData
{
    Win32FileAttributeData attributes;
    uint32_t tag, reserved;
    Utf16Char name[260], alternate[14];
};

static_assert(sizeof(FindData) == 592);
} // namespace

bool Kernel32::find_close(intptr_t handle)
{
    auto* state = reinterpret_cast<FindState*>(handle);
    if (!state || handle == kInvalidHandle)
    {
        RtSys::set_last_win32_error(kErrorInvalidHandle);
        return false;
    }
    int result = ::closedir(state->directory);
    int error = errno;
    std::free(state->pattern);
    std::free(state);
    if (result != 0)
        set_last_error_from_errno(error);
    return result == 0;
}

bool Kernel32::find_next(intptr_t handle, void* data)
{
    auto* state = reinterpret_cast<FindState*>(handle);
    if (!state || handle == kInvalidHandle || !data)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    for (;;)
    {
        errno = 0;
        auto* entry = ::readdir(state->directory);
        if (!entry)
        {
            if (errno)
                set_last_error_from_errno(errno);
            else
                RtSys::set_last_win32_error(18); // ERROR_NO_MORE_FILES
            return false;
        }
        if (::fnmatch(state->pattern, entry->d_name, 0))
            continue;
        struct stat st;
        int fd = ::dirfd(state->directory);
        if (::fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0)
        {
            if (errno == ENOENT)
                continue;
            set_last_error_from_errno(errno);
            return false;
        }
        FindData found{};
        fill_attribute_data(st, entry->d_name, found.attributes);
        if (S_ISLNK(st.st_mode))
        {
            found.attributes.FileAttributes |= 0x400;
            found.tag = 0xa000000c; // IO_REPARSE_TAG_SYMLINK
            if (::fstatat(fd, entry->d_name, &st, 0) == 0 && S_ISDIR(st.st_mode))
                found.attributes.FileAttributes |= kFileAttributeDirectory;
        }
        utils::Utf16StringBuilder name;
        name.append_utf8_str(entry->d_name);
        if (name.length() >= 260)
        {
            RtSys::set_last_win32_error(206);
            return false;
        }
        std::memcpy(found.name, name.get_const_chars(), name.length() * sizeof(Utf16Char));
        std::memcpy(data, &found, sizeof(found));
        return true;
    }
}

intptr_t Kernel32::find_first(const Utf16Char* path, int level, void* data, int operation, intptr_t filter, int flags)
{
    utils::Utf8StringBuilder utf8;
    if (!data || operation || filter || (level != 0 && level != 1) || (flags & ~2) || !utf16_path_to_utf8(path, utf8))
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return kInvalidHandle;
    }
    char* text = utf8.get_mut_chars();
    char* slash = std::strrchr(text, '/');
    const char* pattern = slash ? slash + 1 : text;
    if (slash)
        *slash = 0;
    DIR* directory = ::opendir(slash ? (slash == text ? "/" : text) : ".");
    if (!directory)
    {
        set_last_error_from_errno(errno);
        return kInvalidHandle;
    }
    auto* state = static_cast<FindState*>(std::malloc(sizeof(FindState)));
    if (!state || !(state->pattern = ::strdup(pattern)))
    {
        std::free(state);
        ::closedir(directory);
        RtSys::set_last_win32_error(8);
        return kInvalidHandle;
    }
    state->directory = directory;
    intptr_t handle = reinterpret_cast<intptr_t>(state);
    if (find_next(handle, data))
        return handle;
    int error = RtSys::get_last_win32_error();
    find_close(handle);
    RtSys::set_last_win32_error(error == 18 ? 2 : error);
    return kInvalidHandle;
}

int32_t Kernel32::query_directory(intptr_t file, intptr_t event, intptr_t apc, void* context, void* status, void* buffer, uint32_t length, int32_t info_class,
                                  uint8_t single, void* pattern, uint8_t restart)
{
    constexpr int32_t no_more = static_cast<int32_t>(0x80000006);
    constexpr int32_t invalid = static_cast<int32_t>(0xc000000d);
    constexpr int32_t unsupported = static_cast<int32_t>(0xc00000bb);
    if (!status || !buffer)
        return invalid;
    auto finish = [&](int32_t code, size_t bytes)
    {
        const uintptr_t result[] = {static_cast<uint32_t>(code), bytes};
        std::memcpy(status, result, sizeof(result));
        return code;
    };
    if (info_class != 2 || event || apc || context || pattern)
        return finish(unsupported, 0);
    if (length < 68)
        return finish(invalid, 0);
    // dup shares the directory cursor with the file handle. Restore the precise
    // readdir cookie before closing the buffered stream so the next batch resumes.
    int fd = ::dup(static_cast<int>(file));
    if (fd < 0)
        return finish(static_cast<int32_t>(0xc0000008), 0);
    DIR* stream = ::fdopendir(fd);
    if (!stream)
    {
        ::close(fd);
        return finish(static_cast<int32_t>(0xc0000103), 0);
    }
    if (restart)
        ::rewinddir(stream);
    size_t used = 0, previous = 0;
    int32_t code = no_more;
    long resume;
    auto* out = static_cast<uint8_t*>(buffer);
    for (;;)
    {
        resume = ::telldir(stream);
        errno = 0;
        auto* entry = ::readdir(stream);
        if (!entry)
        {
            if (errno)
                code = static_cast<int32_t>(0xc0000185);
            break;
        }
        struct stat st;
        if (::fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) < 0)
        {
            if (errno == ENOENT)
                continue;
            code = static_cast<int32_t>(errno == EACCES ? 0xc0000022 : 0xc0000185);
            break;
        }
        utils::Utf16StringBuilder name;
        name.append_utf8_str(entry->d_name);
        uint32_t bytes = static_cast<uint32_t>(name.length() * sizeof(Utf16Char));
        size_t record = (68 + bytes + 7) & ~size_t(7);
        if (record > length - used)
        {
            if (!used)
                code = static_cast<int32_t>(0x80000005);
            break;
        }
        if (used)
        {
            uint32_t distance = static_cast<uint32_t>(used - previous);
            std::memcpy(out + previous, &distance, sizeof(distance));
        }
        auto* start = out + used;
        std::memset(start, 0, 68);
        const int64_t values[6] = {stat_birth_time(st),
                                   stat_access_time(st),
                                   stat_write_time(st),
                                   stat_change_time(st),
                                   static_cast<int64_t>(st.st_size),
                                   static_cast<int64_t>(st.st_blocks) * 512};
        std::memcpy(start + 8, values, sizeof(values));
        uint32_t attributes = attributes_from_stat(st, entry->d_name);
        if (S_ISLNK(st.st_mode))
        {
            attributes |= 0x400; // FILE_ATTRIBUTE_REPARSE_POINT
            struct stat target;
            if (::fstatat(fd, entry->d_name, &target, 0) == 0 && S_ISDIR(target.st_mode))
                attributes |= kFileAttributeDirectory;
        }
        std::memcpy(start + 56, &attributes, sizeof(attributes));
        std::memcpy(start + 60, &bytes, sizeof(bytes));
        std::memcpy(start + 68, name.get_const_chars(), bytes);
        previous = used;
        used += record;
        code = 0;
        if (single)
        {
            resume = ::telldir(stream);
            break;
        }
    }
    if (resume < 0 || ::lseek(fd, resume, SEEK_SET) < 0)
        code = static_cast<int32_t>(0xc0000185);
    ::closedir(stream);
    return finish(code, used);
}

#endif
#endif

#if defined(LEANCLR_EXECUTION_FULL)
uint32_t Kernel32::get_long_path_name(const Utf16Char* path, Utf16Char* buffer, uint32_t capacity)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::GetLongPathNameW(reinterpret_cast<LPCWSTR>(path), reinterpret_cast<LPWSTR>(buffer), capacity);
#else
    utils::Utf8StringBuilder name;
    if (!utf16_path_to_utf8(path, name))
        return 0;
    struct stat info;
    if (::stat(name.get_const_chars(), &info) != 0)
    {
        set_last_error_from_errno(errno);
        return 0;
    }
    return copy_utf16_to_kernel32_buffer(path, utils::StringUtil::get_utf16chars_length(path), capacity, buffer);
#endif
}
#ifndef LEANCLR_PLATFORM_WIN
bool Kernel32::set_thread_error_mode(uint32_t mode, uint32_t& old_mode)
{
    // POSIX never opens the Win32 system error dialogs. Preserve the mode
    // on the calling thread so nested CoreLib suppression scopes restore it.
    static thread_local uint32_t current = 0;
    if (mode & ~uint32_t(0x8003))
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    old_mode = current;
    current = mode;
    return true;
}
#endif
#endif

uint64_t Kernel32::get_tick_count64()
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<uint64_t>(::GetTickCount64());
#else
    int64_t milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return milliseconds > 0 ? static_cast<uint64_t>(milliseconds) : 0;
#endif
}

bool Kernel32::get_system_times(int64_t* idle_time, int64_t* kernel_time, int64_t* user_time)
{
#ifdef LEANCLR_PLATFORM_WIN
    FILETIME idle{};
    FILETIME kernel{};
    FILETIME user{};
    FILETIME* idle_ptr = idle_time != nullptr ? &idle : nullptr;
    FILETIME* kernel_ptr = kernel_time != nullptr ? &kernel : nullptr;
    FILETIME* user_ptr = user_time != nullptr ? &user : nullptr;
    if (::GetSystemTimes(idle_ptr, kernel_ptr, user_ptr) == 0)
    {
        return false;
    }
    auto to_int64 = [](const FILETIME& time) -> int64_t
    {
        ULARGE_INTEGER value{};
        value.LowPart = time.dwLowDateTime;
        value.HighPart = time.dwHighDateTime;
        return static_cast<int64_t>(value.QuadPart);
    };
    if (idle_time != nullptr)
    {
        *idle_time = to_int64(idle);
    }
    if (kernel_time != nullptr)
    {
        *kernel_time = to_int64(kernel);
    }
    if (user_time != nullptr)
    {
        *user_time = to_int64(user);
    }
    return true;
#else
    int64_t now = os::Time::get_system_time_as_file_time();
    if (idle_time != nullptr)
    {
        *idle_time = 0;
    }
    if (kernel_time != nullptr)
    {
        *kernel_time = now;
    }
    if (user_time != nullptr)
    {
        *user_time = now;
    }
    return true;
#endif
}

intptr_t Kernel32::get_current_thread()
{
#ifdef LEANCLR_PLATFORM_WIN
    return reinterpret_cast<intptr_t>(::GetCurrentThread());
#else
    return static_cast<intptr_t>(-2);
#endif
}

int32_t Kernel32::get_current_thread_id()
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<int32_t>(::GetCurrentThreadId());
#elif defined(LEANCLR_EXECUTION_FULL) && defined(__linux__)
    return static_cast<int32_t>(::syscall(SYS_gettid));
#else
    return 1;
#endif
}

bool Kernel32::get_thread_io_pending_flag(intptr_t thread_handle, int32_t* is_io_pending)
{
    if (is_io_pending == nullptr)
    {
        return false;
    }
#ifdef LEANCLR_PLATFORM_WIN
    BOOL pending = FALSE;
    if (::GetThreadIOPendingFlag(reinterpret_cast<HANDLE>(thread_handle), &pending) == 0)
    {
        *is_io_pending = 0;
        return false;
    }
    *is_io_pending = pending != FALSE ? 1 : 0;
    return true;
#else
    (void)thread_handle;
    *is_io_pending = 0;
    return true;
#endif
}

intptr_t Kernel32::get_std_handle(int32_t std_handle)
{
#ifdef LEANCLR_PLATFORM_WIN
    return reinterpret_cast<intptr_t>(::GetStdHandle(static_cast<DWORD>(std_handle)));
#else
    switch (std_handle)
    {
    case -10:
        return os::File::get_stdin();
    case -11:
        return os::File::get_stdout();
    case -12:
        return os::File::get_stderr();
    default:
        return static_cast<intptr_t>(-1);
    }
#endif
}

bool Kernel32::get_console_screen_buffer_info(intptr_t handle, void* info)
{
#ifdef LEANCLR_PLATFORM_WIN
    if (info == nullptr)
    {
        return false;
    }
    CONSOLE_SCREEN_BUFFER_INFO native_info{};
    if (::GetConsoleScreenBufferInfo(reinterpret_cast<HANDLE>(handle), &native_info) == 0)
    {
        return false;
    }
    // Managed System.ConsoleScreenBufferInfo matches WIN32 CONSOLE_SCREEN_BUFFER_INFO layout.
    std::memcpy(info, &native_info, sizeof(CONSOLE_SCREEN_BUFFER_INFO));
    return true;
#else
    (void)handle;
    (void)info;
    return false;
#endif
}

#ifdef LEANCLR_PLATFORM_WIN
namespace
{

// Matches System.WindowsConsoleDriver.InputRecord in mscorlib (flattened KEY_EVENT fields).
struct ManagedInputRecord
{
    int16_t event_type;
    bool key_down;
    int16_t repeat_count;
    int16_t virtual_key_code;
    int16_t virtual_scan_code;
    char16_t character;
    int32_t control_key_state;
    int32_t pad1;
    bool pad2;
};

void write_managed_input_record(void* dest, const INPUT_RECORD& native) noexcept
{
    ManagedInputRecord managed{};
    managed.event_type = static_cast<int16_t>(native.EventType);
    if (native.EventType == KEY_EVENT)
    {
        const KEY_EVENT_RECORD& key = native.Event.KeyEvent;
        managed.key_down = key.bKeyDown != FALSE;
        managed.repeat_count = static_cast<int16_t>(key.wRepeatCount);
        managed.virtual_key_code = static_cast<int16_t>(key.wVirtualKeyCode);
        managed.virtual_scan_code = static_cast<int16_t>(key.wVirtualScanCode);
        managed.character = key.uChar.UnicodeChar;
        managed.control_key_state = static_cast<int32_t>(key.dwControlKeyState);
    }
    std::memcpy(dest, &managed, sizeof(ManagedInputRecord));
}

} // namespace
#endif

bool Kernel32::peek_console_input(intptr_t handle, void* record, int32_t length, int32_t* events_read)
{
#ifdef LEANCLR_PLATFORM_WIN
    if (record == nullptr || events_read == nullptr || length <= 0)
    {
        return false;
    }

    INPUT_RECORD native_record{};
    DWORD native_events_read = 0;
    if (::PeekConsoleInput(reinterpret_cast<HANDLE>(handle), &native_record, static_cast<DWORD>(length), &native_events_read) == 0)
    {
        return false;
    }

    write_managed_input_record(record, native_record);
    *events_read = static_cast<int32_t>(native_events_read);
    return true;
#else
    (void)handle;
    (void)record;
    (void)length;
    (void)events_read;
    return false;
#endif
}

bool Kernel32::read_console_input(intptr_t handle, void* record, int32_t length, int32_t* events_read)
{
#ifdef LEANCLR_PLATFORM_WIN
    if (record == nullptr || events_read == nullptr || length <= 0)
    {
        return false;
    }

    INPUT_RECORD native_record{};
    DWORD native_events_read = 0;
    if (::ReadConsoleInput(reinterpret_cast<HANDLE>(handle), &native_record, static_cast<DWORD>(length), &native_events_read) == 0)
    {
        return false;
    }

    write_managed_input_record(record, native_record);
    *events_read = static_cast<int32_t>(native_events_read);
    return true;
#else
    (void)handle;
    (void)record;
    (void)length;
    (void)events_read;
    return false;
#endif
}

bool Kernel32::get_console_mode(intptr_t handle, int32_t* mode)
{
#ifdef LEANCLR_PLATFORM_WIN
    if (mode == nullptr)
    {
        return false;
    }
    DWORD native_mode = 0;
    if (::GetConsoleMode(reinterpret_cast<HANDLE>(handle), &native_mode) == 0)
    {
        return false;
    }
    *mode = static_cast<int32_t>(native_mode);
    return true;
#else
    (void)handle;
    (void)mode;
    return false;
#endif
}

bool Kernel32::set_console_mode(intptr_t handle, int32_t mode)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::SetConsoleMode(reinterpret_cast<HANDLE>(handle), static_cast<DWORD>(mode)) != 0;
#else
    (void)handle;
    (void)mode;
    return false;
#endif
}

int32_t Kernel32::format_message(int32_t flags, intptr_t source, uint32_t message_id, int32_t language_id, void* buffer, int32_t buffer_chars,
                                 intptr_t arguments)
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<int32_t>(::FormatMessageW(static_cast<DWORD>(flags), reinterpret_cast<LPCVOID>(source), static_cast<DWORD>(message_id),
                                                 static_cast<DWORD>(language_id), reinterpret_cast<LPWSTR>(buffer), static_cast<DWORD>(buffer_chars),
                                                 reinterpret_cast<va_list*>(arguments)));
#else
    (void)flags;
    (void)source;
    (void)message_id;
    (void)language_id;
    (void)buffer;
    (void)buffer_chars;
    (void)arguments;
    return 0;
#endif
}

uint32_t Kernel32::get_full_path_name(const Utf16Char* path, uint32_t buffer_length, Utf16Char* buffer, intptr_t file_part)
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<uint32_t>(::GetFullPathNameW(reinterpret_cast<LPCWSTR>(path), static_cast<DWORD>(buffer_length), reinterpret_cast<LPWSTR>(buffer),
                                                    reinterpret_cast<LPWSTR*>(file_part)));
#else
    utils::Utf8StringBuilder path_utf8;
    if (!utf16_path_to_utf8(path, path_utf8))
    {
        return 0;
    }

    utils::Utf8StringBuilder full_path_utf8;
    const char* raw_path = path_utf8.get_const_chars();
    if (raw_path[0] == '/')
    {
        full_path_utf8.append_cstr(raw_path);
    }
    else
    {
        utils::Utf8StringBuilder cwd_utf8;
        if (!get_current_directory_utf8(cwd_utf8))
        {
            return 0;
        }
        full_path_utf8.append_cstr(cwd_utf8.get_const_chars(), cwd_utf8.length());
        if (cwd_utf8.length() == 0 || cwd_utf8.get_const_chars()[cwd_utf8.length() - 1] != '/')
        {
            full_path_utf8.append_char('/');
        }
        full_path_utf8.append_cstr(raw_path);
    }

    utils::Utf16StringBuilder full_path_utf16;
    full_path_utf16.append_utf8_str(full_path_utf8.get_const_chars(), full_path_utf8.length());
    uint32_t length = static_cast<uint32_t>(full_path_utf16.length());
    uint32_t result = copy_utf16_to_kernel32_buffer(full_path_utf16.get_const_chars(), length, buffer_length, buffer);
    if (file_part != 0)
    {
        Utf16Char** file_part_ptr = reinterpret_cast<Utf16Char**>(file_part);
        *file_part_ptr = nullptr;
        if (buffer != nullptr && result == length)
        {
            uint32_t index = length;
            while (index > 0)
            {
                if (buffer[index - 1] == static_cast<Utf16Char>('/'))
                {
                    *file_part_ptr = buffer + index;
                    break;
                }
                --index;
            }
        }
    }
    RtSys::set_last_win32_error(0);
    return result;
#endif
}

intptr_t Kernel32::create_event_ex(intptr_t security_attributes, const Utf16Char* name, uint32_t flags, uint32_t desired_access)
{
#ifdef LEANCLR_PLATFORM_WIN
    HANDLE handle = ::CreateEventExW(reinterpret_cast<LPSECURITY_ATTRIBUTES>(security_attributes), reinterpret_cast<LPCWSTR>(name), static_cast<DWORD>(flags),
                                     static_cast<DWORD>(desired_access));
    return reinterpret_cast<intptr_t>(handle);
#elif defined(LEANCLR_EXECUTION_FULL)
    if (name)
    {
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return 0;
    }
    return event_wait::create((flags & 1) != 0, (flags & 2) != 0);
#else
    (void)security_attributes;
    (void)desired_access;
    if (name != nullptr)
    {
        return 0;
    }
    constexpr uint32_t create_event_manual_reset = 0x1;
    constexpr uint32_t create_event_initial_set = 0x2;
    auto* ev = new Event((flags & create_event_manual_reset) != 0, (flags & create_event_initial_set) != 0);
    auto* handle = new EventHandle(ev);
    intptr_t result = reinterpret_cast<intptr_t>(handle);
    register_kernel32_event_handle(result);
    return result;
#endif
}

intptr_t Kernel32::open_event(uint32_t desired_access, int32_t inherit_handle, const Utf16Char* name)
{
#ifdef LEANCLR_PLATFORM_WIN
    HANDLE handle = ::OpenEventW(static_cast<DWORD>(desired_access), inherit_handle != 0 ? TRUE : FALSE, reinterpret_cast<LPCWSTR>(name));
    return reinterpret_cast<intptr_t>(handle);
#else
    (void)desired_access;
    (void)inherit_handle;
    (void)name;
    return 0;
#endif
}

bool Kernel32::set_event(intptr_t handle)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::SetEvent(reinterpret_cast<HANDLE>(handle)) != 0;
#elif defined(LEANCLR_EXECUTION_FULL)
    return event_wait::set(handle, true);
#else
    if (handle == 0)
    {
        return false;
    }
    return reinterpret_cast<EventHandle*>(handle)->get().set();
#endif
}

bool Kernel32::reset_event(intptr_t handle)
{
#ifdef LEANCLR_PLATFORM_WIN
    return ::ResetEvent(reinterpret_cast<HANDLE>(handle)) != 0;
#elif defined(LEANCLR_EXECUTION_FULL)
    return event_wait::set(handle, false);
#else
    if (handle == 0)
    {
        return false;
    }
    return reinterpret_cast<EventHandle*>(handle)->get().reset();
#endif
}

#if defined(LEANCLR_EXECUTION_FULL)
#ifdef LEANCLR_PLATFORM_WIN
// Preserve the caller's deadline and allow terminal shutdown to wake background
// workers blocked on a Win32 object that is owned by the managed application.
template <class Wait>
static DWORD worker_wait(DWORD timeout, Wait wait)
{
    if (!vm::Thread::is_runtime_worker() || timeout <= 250)
        return wait(timeout);
    const ULONGLONG start = ::GetTickCount64();
    DWORD remaining = timeout;
    for (;;)
    {
        DWORD result = wait(std::min<DWORD>(remaining, 250));
        if (result != WAIT_TIMEOUT || vm::Thread::stopping_worker())
            return result;
        if (timeout != INFINITE)
        {
            auto elapsed = ::GetTickCount64() - start;
            if (elapsed >= timeout)
                return WAIT_TIMEOUT;
            remaining = timeout - static_cast<DWORD>(elapsed);
        }
    }
}

template <class Wait>
static DWORD native_wait(int32_t milliseconds, Wait wait)
{
    DWORD result, error = 0;
    {
        vm::NativeWaitScope native(milliseconds != 0);
        result = wait();
        if (result == WAIT_FAILED)
            error = ::GetLastError();
    }
    if (result == WAIT_FAILED)
        ::SetLastError(error);
    return result;
}
#endif

int32_t Kernel32::signal_and_wait(intptr_t signal, intptr_t target, int32_t milliseconds)
{
#ifdef LEANCLR_PLATFORM_WIN
    return static_cast<int32_t>(native_wait(
        milliseconds,
        [&] { return ::SignalObjectAndWait(reinterpret_cast<HANDLE>(signal), reinterpret_cast<HANDLE>(target), static_cast<DWORD>(milliseconds), FALSE); }));
#else
    return event_wait::signal_and_wait(signal, target, milliseconds);
#endif
}
#endif
int32_t Kernel32::wait_for_single_object_ex(intptr_t handle, int32_t milliseconds, int32_t alertable)
{
#ifdef LEANCLR_PLATFORM_WIN
    DWORD timeout = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
#if defined(LEANCLR_EXECUTION_FULL)
    DWORD result =
        native_wait(milliseconds,
                    [&]
                    {
                        return worker_wait(timeout, [&](DWORD slice)
                                           { return ::WaitForSingleObjectEx(reinterpret_cast<HANDLE>(handle), slice, alertable != 0 ? TRUE : FALSE); });
                    });
#else
    DWORD result = ::WaitForSingleObjectEx(reinterpret_cast<HANDLE>(handle), timeout, alertable != 0 ? TRUE : FALSE);
#endif
    return static_cast<int32_t>(result);
#elif defined(LEANCLR_EXECUTION_FULL)
    return event_wait::wait(&handle, 1, false, milliseconds);
#else
    (void)handle;
    (void)milliseconds;
    (void)alertable;
    return 0;
#endif
}

int32_t Kernel32::wait_for_multiple_objects_ex(intptr_t* handles, int32_t count, int32_t wait_all, int32_t milliseconds)
{
    if (handles == nullptr || count <= 0)
    {
        return static_cast<int32_t>(0xFFFFFFFF);
    }
#ifdef LEANCLR_PLATFORM_WIN
    DWORD timeout = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
    DWORD handle_count = static_cast<DWORD>(count);
    HANDLE native_handles[MAXIMUM_WAIT_OBJECTS]{};
    if (handle_count > MAXIMUM_WAIT_OBJECTS)
    {
        return static_cast<int32_t>(0xFFFFFFFF);
    }
    for (DWORD i = 0; i < handle_count; ++i)
    {
        native_handles[i] = reinterpret_cast<HANDLE>(handles[i]);
    }
#if defined(LEANCLR_EXECUTION_FULL)
    DWORD result =
        native_wait(milliseconds,
                    [&]
                    {
                        return worker_wait(timeout, [&](DWORD slice)
                                           { return ::WaitForMultipleObjectsEx(handle_count, native_handles, wait_all != 0 ? TRUE : FALSE, slice, FALSE); });
                    });
#else
    DWORD result = ::WaitForMultipleObjectsEx(handle_count, native_handles, wait_all != 0 ? TRUE : FALSE, timeout, FALSE);
#endif
    return static_cast<int32_t>(result);
#elif defined(LEANCLR_EXECUTION_FULL)
    return event_wait::wait(handles, count, wait_all != 0, milliseconds);
#else
    (void)wait_all;
    (void)milliseconds;
    return 0;
#endif
}

#if defined(__linux__) && defined(LEANCLR_EXECUTION_FULL)
namespace
{
struct ZoneTransition
{
    uint16_t year, month, weekday, week, hour, minute, second, milliseconds;
};

struct ZoneInfo
{
    int32_t bias;
    char16_t standard_name[32];
    ZoneTransition standard_date;
    int32_t standard_bias;
    char16_t daylight_name[32];
    ZoneTransition daylight_date;
    int32_t daylight_bias;
};

struct DynamicZoneInfo
{
    ZoneInfo current;
    char16_t key_name[128];
    uint8_t dynamic_daylight_time_disabled;
};

static_assert(sizeof(ZoneInfo) == 172 && sizeof(DynamicZoneInfo) == 432);

void zone_name(char16_t (&dest)[32], const char* abbreviation)
{
    for (size_t i = 0; abbreviation && abbreviation[i] && i < 31; ++i)
        dest[i] = static_cast<unsigned char>(abbreviation[i]);
}

uint32_t local_zone_info(void* buffer, bool dynamic)
{
    const time_t now = time(nullptr);
    struct tm current{};
    if (!buffer || !localtime_r(&now, &current))
        return UINT32_MAX;
    ZoneInfo zone{};
    struct tm january{};
    january.tm_year = current.tm_year;
    january.tm_mday = 1;
    january.tm_isdst = -1;
    time_t first = mktime(&january);
    january.tm_year++;
    january.tm_isdst = -1;
    const time_t end = mktime(&january);
    struct tm before{};
    if (first == -1 || end == -1 || !localtime_r(&first, &before))
        return UINT32_MAX;
    int32_t standard = -int32_t(before.tm_gmtoff / 60), daylight = standard;
    zone_name(zone.standard_name, before.tm_zone);
    for (time_t day = first; day < end;)
    {
        const time_t next = day + 86400 < end ? day + 86400 : end;
        struct tm after{};
        if (!localtime_r(&next, &after))
            return UINT32_MAX;
        if (after.tm_isdst != before.tm_isdst)
        {
            time_t low = day, high = next;
            while (high - low > 1)
            {
                time_t middle = low + (high - low) / 2;
                struct tm value{};
                if (!localtime_r(&middle, &value))
                    return UINT32_MAX;
                if (value.tm_isdst == before.tm_isdst)
                    low = middle;
                else
                    high = middle;
            }
            const time_t wall = high + before.tm_gmtoff;
            struct tm local{};
            if (!gmtime_r(&wall, &local))
                return UINT32_MAX;
            // Windows uses week 5 for the last occurrence in the month.
            time_t week_later = wall + 7 * 86400;
            struct tm following{};
            if (!gmtime_r(&week_later, &following))
                return UINT32_MAX;
            auto& date = after.tm_isdst ? zone.daylight_date : zone.standard_date;
            date = {0,
                    uint16_t(local.tm_mon + 1),
                    uint16_t(local.tm_wday),
                    uint16_t(following.tm_mon != local.tm_mon ? 5 : 1 + (local.tm_mday - 1) / 7),
                    uint16_t(local.tm_hour),
                    uint16_t(local.tm_min),
                    uint16_t(local.tm_sec),
                    0};
        }
        if (after.tm_isdst)
        {
            daylight = -int32_t(after.tm_gmtoff / 60);
            zone_name(zone.daylight_name, after.tm_zone);
        }
        else
        {
            standard = -int32_t(after.tm_gmtoff / 60);
            zone_name(zone.standard_name, after.tm_zone);
        }
        day = next;
        before = after;
    }
    zone.bias = standard;
    zone.daylight_bias = daylight - standard;
    if (dynamic)
        memset(buffer, 0, sizeof(DynamicZoneInfo));
    memcpy(buffer, &zone, sizeof(zone));
    return zone.daylight_date.month && zone.standard_date.month ? (current.tm_isdst ? 2u : 1u) : 0u;
}
} // namespace

uint32_t Kernel32::get_time_zone_information(void* buffer)
{
    return local_zone_info(buffer, false);
}

uint32_t Kernel32::get_dynamic_time_zone_information(void* buffer)
{
    return local_zone_info(buffer, true);
}
#endif

#ifdef LEANCLR_PLATFORM_WIN
bool Kernel32::set_thread_error_mode(uint32_t mode, uint32_t& old_mode)
{
    // SetThreadErrorMode (Vista+, kernel32): per-thread error mode; does not
    // change the process-wide default the way SetErrorMode does.
    // https://learn.microsoft.com/en-us/windows/win32/api/errhandlingapi/nf-errhandlingapi-setthreaderrormode
    //
    // Use DWORD at the API boundary: Win32 typedefs DWORD as unsigned long;
    // uint32_t is often unsigned int - passing &uint32_t where LPDWORD is
    // expected can trigger MSVC C4312-style strictness issues.
    DWORD old = 0;
    const DWORD new_mode = static_cast<DWORD>(mode);
    if (::SetThreadErrorMode(new_mode, &old) == 0)
    {
        old_mode = 0;
        return false;
    }
    old_mode = static_cast<uint32_t>(old);
    return true;
}

bool Kernel32::get_file_attributes_ex_private(vm::RtString* name, uint32_t file_info_level, void* file_info)
{
    return ::GetFileAttributesExW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(name)), static_cast<GET_FILEEX_INFO_LEVELS>(file_info_level),
                                  file_info) != 0;
}

intptr_t Kernel32::find_first_file_ex_private(vm::RtString* lp_file_name, uint32_t f_info_level_id, void* lp_find_file_data, uint32_t f_search_op,
                                              intptr_t lp_search_filter, int32_t dw_additional_flags)
{
    // https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-findfirstfileexw
    if (lp_file_name == nullptr || lp_find_file_data == nullptr)
        return reinterpret_cast<intptr_t>(INVALID_HANDLE_VALUE);

    LPVOID search_filter = (lp_search_filter != 0) ? reinterpret_cast<LPVOID>(lp_search_filter) : nullptr;
    HANDLE h = ::FindFirstFileExW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(lp_file_name)), static_cast<FINDEX_INFO_LEVELS>(f_info_level_id),
                                  lp_find_file_data, static_cast<FINDEX_SEARCH_OPS>(f_search_op), search_filter, static_cast<DWORD>(dw_additional_flags));
    return reinterpret_cast<intptr_t>(h);
}

uint32_t Kernel32::get_time_zone_information(void* lp_time_zone_information)
{
    if (lp_time_zone_information == nullptr)
        return 0;
    return static_cast<uint32_t>(::GetTimeZoneInformation(static_cast<TIME_ZONE_INFORMATION*>(lp_time_zone_information)));
}

uint32_t Kernel32::get_dynamic_time_zone_information(void* lp_dynamic_tz)
{
    if (lp_dynamic_tz == nullptr)
        return 0;
    return static_cast<uint32_t>(::GetDynamicTimeZoneInformation(static_cast<DYNAMIC_TIME_ZONE_INFORMATION*>(lp_dynamic_tz)));
}

bool Kernel32::delete_volume_mount_point_private(vm::RtString* mount_point)
{
    if (mount_point == nullptr)
        return false;
    return ::DeleteVolumeMountPointW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(mount_point))) != 0;
}

bool Kernel32::free_library(intptr_t h_module)
{
    if (h_module == 0)
        return false;
    return ::FreeLibrary(reinterpret_cast<HMODULE>(h_module)) != 0;
}

intptr_t Kernel32::load_library_ex(vm::RtString* lib_filename, intptr_t reserved, int32_t flags)
{
    if (lib_filename == nullptr)
        return 0;
    return load_library_ex(vm::String::get_chars_ptr(lib_filename), reserved, flags);
}

intptr_t Kernel32::load_library_ex(const Utf16Char* lib_filename, intptr_t reserved, int32_t flags)
{
    (void)reserved;
    if (lib_filename == nullptr)
        return 0;
    HMODULE m = ::LoadLibraryExW(reinterpret_cast<LPCWSTR>(lib_filename), nullptr, static_cast<DWORD>(flags));
    return reinterpret_cast<intptr_t>(m);
}

intptr_t Kernel32::get_proc_address(intptr_t h_module, const char* proc_name)
{
    if (h_module == 0 || proc_name == nullptr)
        return 0;
    FARPROC proc = ::GetProcAddress(reinterpret_cast<HMODULE>(h_module), proc_name);
    return reinterpret_cast<intptr_t>(proc);
}

uint32_t Kernel32::get_temp_path(uint32_t buffer_length, Utf16Char* buffer)
{
    using GetPath = decltype(&::GetTempPathW);
    static const auto get_path2 = reinterpret_cast<GetPath>(::GetProcAddress(::GetModuleHandleW(L"kernel32.dll"), "GetTempPath2W"));
    return (get_path2 ? get_path2 : ::GetTempPathW)(buffer_length, reinterpret_cast<LPWSTR>(buffer));
}

bool Kernel32::close_handle(intptr_t handle)
{
    if (handle == 0 || handle == reinterpret_cast<intptr_t>(INVALID_HANDLE_VALUE))
        return false;
    return ::CloseHandle(reinterpret_cast<HANDLE>(handle)) != 0;
}

bool Kernel32::query_performance_frequency(int64_t* frequency)
{
    if (frequency == nullptr)
        return false;
    LARGE_INTEGER value{};
    if (::QueryPerformanceFrequency(&value) == 0)
        return false;
    *frequency = static_cast<int64_t>(value.QuadPart);
    return true;
}

bool Kernel32::query_performance_counter(int64_t* counter)
{
    if (counter == nullptr)
        return false;
    LARGE_INTEGER value{};
    if (::QueryPerformanceCounter(&value) == 0)
        return false;
    *counter = static_cast<int64_t>(value.QuadPart);
    return true;
}

void Kernel32::initialize_critical_section(void* critical_section)
{
    if (critical_section == nullptr)
        return;
    ::InitializeCriticalSection(static_cast<CRITICAL_SECTION*>(critical_section));
}

void Kernel32::delete_critical_section(void* critical_section)
{
    if (critical_section == nullptr)
        return;
    ::DeleteCriticalSection(static_cast<CRITICAL_SECTION*>(critical_section));
}

void Kernel32::enter_critical_section(void* critical_section)
{
    if (critical_section == nullptr)
        return;
#if defined(LEANCLR_EXECUTION_FULL)
    if (::TryEnterCriticalSection(static_cast<CRITICAL_SECTION*>(critical_section)))
        return;
    vm::NativeWaitScope native;
#endif
    ::EnterCriticalSection(static_cast<CRITICAL_SECTION*>(critical_section));
}

void Kernel32::leave_critical_section(void* critical_section)
{
    if (critical_section == nullptr)
        return;
    ::LeaveCriticalSection(static_cast<CRITICAL_SECTION*>(critical_section));
}

void Kernel32::initialize_condition_variable(void* condition_variable)
{
    if (condition_variable == nullptr)
        return;
    ::InitializeConditionVariable(static_cast<CONDITION_VARIABLE*>(condition_variable));
}

bool Kernel32::sleep_condition_variable_cs(void* condition_variable, void* critical_section, int32_t milliseconds)
{
    if (condition_variable == nullptr || critical_section == nullptr)
        return false;
    DWORD timeout = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
#if defined(LEANCLR_EXECUTION_FULL)
    DWORD status, error;
    {
        vm::NativeWaitScope native;
        status = worker_wait(
            timeout,
            [&](DWORD slice)
            {
                if (::SleepConditionVariableCS(static_cast<CONDITION_VARIABLE*>(condition_variable), static_cast<CRITICAL_SECTION*>(critical_section), slice))
                    return static_cast<DWORD>(WAIT_OBJECT_0);
                return static_cast<DWORD>(::GetLastError() == ERROR_TIMEOUT ? WAIT_TIMEOUT : WAIT_FAILED);
            });
        error = status == WAIT_TIMEOUT ? ERROR_TIMEOUT : ::GetLastError();
    }
    if (status != WAIT_OBJECT_0)
        ::SetLastError(error);
    return status == WAIT_OBJECT_0;
#else
    return ::SleepConditionVariableCS(static_cast<CONDITION_VARIABLE*>(condition_variable), static_cast<CRITICAL_SECTION*>(critical_section), timeout) != 0;
#endif
}

void Kernel32::wake_condition_variable(void* condition_variable)
{
    if (condition_variable == nullptr)
        return;
    ::WakeConditionVariable(static_cast<CONDITION_VARIABLE*>(condition_variable));
}

intptr_t Kernel32::create_io_completion_port(intptr_t file_handle, intptr_t existing_completion_port, uintptr_t completion_key,
                                             int32_t number_of_concurrent_threads)
{
    HANDLE h = ::CreateIoCompletionPort(reinterpret_cast<HANDLE>(file_handle), reinterpret_cast<HANDLE>(existing_completion_port),
                                        static_cast<ULONG_PTR>(completion_key), static_cast<DWORD>(number_of_concurrent_threads));
    return reinterpret_cast<intptr_t>(h);
}

bool Kernel32::post_queued_completion_status(intptr_t completion_port, uint32_t number_of_bytes_transferred, uintptr_t completion_key, intptr_t overlapped)
{
    return ::PostQueuedCompletionStatus(reinterpret_cast<HANDLE>(completion_port), static_cast<DWORD>(number_of_bytes_transferred),
                                        static_cast<ULONG_PTR>(completion_key), reinterpret_cast<LPOVERLAPPED>(overlapped)) != 0;
}

bool Kernel32::get_queued_completion_status(intptr_t completion_port, uint32_t* number_of_bytes_transferred, uintptr_t* completion_key, intptr_t* overlapped,
                                            int32_t milliseconds)
{
    DWORD native_bytes = 0;
    ULONG_PTR native_completion_key = 0;
    LPOVERLAPPED native_overlapped = nullptr;
    DWORD timeout = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
#if defined(LEANCLR_EXECUTION_FULL)
    DWORD error = ERROR_SUCCESS;
    BOOL ok;
    {
        vm::NativeWaitScope native(milliseconds != 0);
        auto status = worker_wait(
            timeout,
            [&](DWORD slice) -> DWORD
            {
                if (::GetQueuedCompletionStatus(reinterpret_cast<HANDLE>(completion_port), &native_bytes, &native_completion_key, &native_overlapped, slice))
                    return WAIT_OBJECT_0;
                error = ::GetLastError();
                return error == WAIT_TIMEOUT ? WAIT_TIMEOUT : WAIT_FAILED;
            });
        ok = status == WAIT_OBJECT_0;
    }
    if (!ok)
        ::SetLastError(error);
#else
    BOOL ok = ::GetQueuedCompletionStatus(reinterpret_cast<HANDLE>(completion_port), &native_bytes, &native_completion_key, &native_overlapped, timeout);
#endif
    if (number_of_bytes_transferred != nullptr)
        *number_of_bytes_transferred = static_cast<uint32_t>(native_bytes);
    if (completion_key != nullptr)
        *completion_key = static_cast<uintptr_t>(native_completion_key);
    if (overlapped != nullptr)
        *overlapped = reinterpret_cast<intptr_t>(native_overlapped);
    return ok != 0;
}

bool Kernel32::get_queued_completion_status_ex(intptr_t completion_port, void* completion_port_entries, int32_t count, int32_t* number_of_entries_removed,
                                               int32_t milliseconds, int32_t alertable)
{
    if (completion_port_entries == nullptr || count <= 0)
    {
        if (number_of_entries_removed != nullptr)
            *number_of_entries_removed = 0;
        return false;
    }

    ULONG native_entries_removed = 0;
    DWORD timeout = milliseconds < 0 ? INFINITE : static_cast<DWORD>(milliseconds);
#if defined(LEANCLR_EXECUTION_FULL)
    OVERLAPPED_ENTRY batch[32];
    DWORD error = ERROR_SUCCESS;
    BOOL ok;
    {
        vm::NativeWaitScope native(milliseconds != 0);
        auto status =
            worker_wait(timeout,
                        [&](DWORD slice) -> DWORD
                        {
                            if (::GetQueuedCompletionStatusEx(reinterpret_cast<HANDLE>(completion_port), batch, static_cast<ULONG>(std::min(count, 32)),
                                                              &native_entries_removed, slice, alertable != 0 ? TRUE : FALSE))
                                return WAIT_OBJECT_0;
                            error = ::GetLastError();
                            return error == WAIT_TIMEOUT ? WAIT_TIMEOUT : WAIT_FAILED;
                        });
        ok = status == WAIT_OBJECT_0;
    }
    if (ok)
        std::memcpy(completion_port_entries, batch, native_entries_removed * sizeof(OVERLAPPED_ENTRY));
    else
        ::SetLastError(error);
#else
    BOOL ok = ::GetQueuedCompletionStatusEx(reinterpret_cast<HANDLE>(completion_port), static_cast<LPOVERLAPPED_ENTRY>(completion_port_entries),
                                            static_cast<ULONG>(count), &native_entries_removed, timeout, alertable != 0 ? TRUE : FALSE);
#endif
    if (number_of_entries_removed != nullptr)
        *number_of_entries_removed = static_cast<int32_t>(native_entries_removed);
    return ok != 0;
}

int32_t Kernel32::copy_file2(vm::RtString* existing, vm::RtString* new_file, void* extended_parameters)
{
    const HRESULT hr = ::CopyFile2(reinterpret_cast<PCWSTR>(vm::String::get_chars_ptr(existing)), reinterpret_cast<PCWSTR>(vm::String::get_chars_ptr(new_file)),
                                   static_cast<COPYFILE2_EXTENDED_PARAMETERS*>(extended_parameters));
    return static_cast<int32_t>(hr);
}

bool Kernel32::copy_file_ex_private(vm::RtString* src, vm::RtString* dst, intptr_t progress_routine, intptr_t progress_data, int32_t* cancel, int32_t flags)
{
    BOOL cancel_flag = *cancel ? TRUE : FALSE;
    const BOOL ok =
        ::CopyFileExW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(src)), reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(dst)),
                      reinterpret_cast<LPPROGRESS_ROUTINE>(progress_routine), reinterpret_cast<LPVOID>(progress_data), &cancel_flag, static_cast<DWORD>(flags));
    *cancel = cancel_flag ? 1 : 0;
    return ok != 0;
}

bool Kernel32::create_directory_private(const Utf16Char* path, void* security_attributes)
{
    return ::CreateDirectoryW(reinterpret_cast<LPCWSTR>(path), static_cast<LPSECURITY_ATTRIBUTES>(security_attributes)) != 0;
}

intptr_t Kernel32::create_file_private(vm::RtString* name, int32_t desired_access, int32_t share_mode, void* security_attributes, int32_t creation_disposition,
                                       int32_t flags_and_attributes, intptr_t template_file)
{
    return create_file_private(vm::String::get_chars_ptr(name), desired_access, share_mode, security_attributes, creation_disposition, flags_and_attributes,
                               template_file);
}

intptr_t Kernel32::create_file_private(const Utf16Char* name, int32_t desired_access, int32_t share_mode, void* security_attributes,
                                       int32_t creation_disposition, int32_t flags_and_attributes, intptr_t template_file)
{
    if (name == nullptr)
        return reinterpret_cast<intptr_t>(INVALID_HANDLE_VALUE);
    HANDLE h = ::CreateFileW(reinterpret_cast<LPCWSTR>(name), static_cast<DWORD>(desired_access), static_cast<DWORD>(share_mode),
                             static_cast<LPSECURITY_ATTRIBUTES>(security_attributes), static_cast<DWORD>(creation_disposition),
                             static_cast<DWORD>(flags_and_attributes), reinterpret_cast<HANDLE>(template_file));
    return reinterpret_cast<intptr_t>(h);
}

bool Kernel32::delete_file_private(vm::RtString* path)
{
    return delete_file_private(path != nullptr ? vm::String::get_chars_ptr(path) : nullptr);
}

bool Kernel32::delete_file_private(const Utf16Char* path)
{
    if (path == nullptr)
        return false;
    return ::DeleteFileW(reinterpret_cast<LPCWSTR>(path)) != 0;
}

bool Kernel32::find_next_file(intptr_t find_handle, void* find_file_data)
{
    if (find_handle == 0 || find_file_data == nullptr)
        return false;
    return ::FindNextFileW(reinterpret_cast<HANDLE>(find_handle), static_cast<LPWIN32_FIND_DATAW>(find_file_data)) != 0;
}

bool Kernel32::get_file_attributes_ex_private(const Utf16Char* name, uint32_t file_info_level, void* file_info)
{
    if (name == nullptr || file_info == nullptr)
        return false;
    return ::GetFileAttributesExW(reinterpret_cast<LPCWSTR>(name), static_cast<GET_FILEEX_INFO_LEVELS>(file_info_level), file_info) != 0;
}

bool Kernel32::get_file_information_by_handle(intptr_t h_file, void* file_information)
{
    if (file_information == nullptr)
        return false;
    return ::GetFileInformationByHandle(reinterpret_cast<HANDLE>(h_file), static_cast<LPBY_HANDLE_FILE_INFORMATION>(file_information)) != 0;
}

bool Kernel32::get_file_information_by_handle_ex(intptr_t h_file, int32_t file_information_class, void* file_information, uint32_t buffer_size)
{
    return ::GetFileInformationByHandleEx(reinterpret_cast<HANDLE>(h_file), static_cast<FILE_INFO_BY_HANDLE_CLASS>(file_information_class), file_information,
                                          static_cast<DWORD>(buffer_size)) != 0;
}

int32_t Kernel32::get_logical_drives()
{
    return static_cast<int32_t>(::GetLogicalDrives());
}

bool Kernel32::move_file_ex_private(const Utf16Char* src, const Utf16Char* dst, uint32_t flags)
{
    return ::MoveFileExW(reinterpret_cast<LPCWSTR>(src), reinterpret_cast<LPCWSTR>(dst), static_cast<DWORD>(flags)) != 0;
}

bool Kernel32::remove_directory_private(const Utf16Char* path)
{
    return ::RemoveDirectoryW(reinterpret_cast<LPCWSTR>(path)) != 0;
}

bool Kernel32::replace_file_private(vm::RtString* replaced_file_name, vm::RtString* replacement_file_name, vm::RtString* backup_file_name,
                                    int32_t replace_flags, intptr_t exclude, intptr_t reserved)
{
    LPCWSTR backup = backup_file_name ? reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(backup_file_name)) : nullptr;
    return ::ReplaceFileW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(replaced_file_name)),
                          reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(replacement_file_name)), backup, static_cast<DWORD>(replace_flags),
                          reinterpret_cast<LPVOID>(exclude), reinterpret_cast<LPVOID>(reserved)) != 0;
}

bool Kernel32::set_file_attributes_private(vm::RtString* name, int32_t attributes)
{
    return ::SetFileAttributesW(reinterpret_cast<LPCWSTR>(vm::String::get_chars_ptr(name)), static_cast<DWORD>(attributes)) != 0;
}

bool Kernel32::set_file_information_by_handle(intptr_t h_file, int32_t file_information_class, void* file_information, uint32_t buffer_size)
{
    return ::SetFileInformationByHandle(reinterpret_cast<HANDLE>(h_file), static_cast<FILE_INFO_BY_HANDLE_CLASS>(file_information_class), file_information,
                                        static_cast<DWORD>(buffer_size)) != 0;
}
#endif

#ifndef LEANCLR_PLATFORM_WIN
uint32_t Kernel32::get_temp_path(uint32_t buffer_length, Utf16Char* buffer)
{
    vm::RtString* temp_path = os::Path::get_temp_path();
    if (temp_path == nullptr)
    {
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return 0;
    }

    const Utf16Char* chars = vm::String::get_chars_ptr(temp_path);
    uint32_t length = static_cast<uint32_t>(vm::String::get_length(temp_path));
    bool needs_separator = length == 0 || (chars[length - 1] != static_cast<Utf16Char>('/') && chars[length - 1] != static_cast<Utf16Char>('\\'));
    uint32_t result_length = length + (needs_separator ? 1u : 0u);
    if (buffer == nullptr || buffer_length <= result_length)
    {
        return result_length + 1;
    }
    if (length > 0)
    {
        std::memcpy(buffer, chars, static_cast<size_t>(length) * sizeof(Utf16Char));
    }
    if (needs_separator)
    {
        buffer[length] = static_cast<Utf16Char>('/');
    }
    buffer[result_length] = 0;
    RtSys::set_last_win32_error(0);
    return result_length;
}

int32_t Kernel32::copy_file2(vm::RtString* existing, vm::RtString* new_file, void* extended_parameters)
{
    (void)extended_parameters;
    utils::Utf8StringBuilder src;
    utils::Utf8StringBuilder dst;
    if (!rt_string_path_to_utf8(existing, src) || !rt_string_path_to_utf8(new_file, dst))
    {
        return static_cast<int32_t>(0x80070000u | static_cast<uint32_t>(kErrorInvalidParameter));
    }
    if (!copy_file_contents(src.get_const_chars(), dst.get_const_chars(), 0))
    {
        int32_t error = RtSys::get_last_win32_error();
        return static_cast<int32_t>(0x80070000u | static_cast<uint32_t>(error & 0xFFFF));
    }
    return 0;
}

bool Kernel32::copy_file_ex_private(vm::RtString* src, vm::RtString* dst, intptr_t progress_routine, intptr_t progress_data, int32_t* cancel, int32_t flags)
{
    (void)progress_routine;
    (void)progress_data;
    if (cancel != nullptr && *cancel != 0)
    {
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return false;
    }
    utils::Utf8StringBuilder src_path;
    utils::Utf8StringBuilder dst_path;
    if (!rt_string_path_to_utf8(src, src_path) || !rt_string_path_to_utf8(dst, dst_path))
    {
        return false;
    }
    return copy_file_contents(src_path.get_const_chars(), dst_path.get_const_chars(), static_cast<uint32_t>(flags));
}

bool Kernel32::create_directory_private(const Utf16Char* path, void* security_attributes)
{
    (void)security_attributes;
    utils::Utf8StringBuilder utf8_path;
    if (!utf16_path_to_utf8(path, utf8_path))
    {
        return false;
    }
    if (::mkdir(utf8_path.get_const_chars(), 0777) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    RtSys::set_last_win32_error(0);
    return true;
}

int32_t Kernel32::get_logical_drives()
{
    RtSys::set_last_win32_error(0);
    return 0;
}

bool Kernel32::move_file_ex_private(const Utf16Char* src, const Utf16Char* dst, uint32_t flags)
{
    if ((flags & kMoveFileDelayUntilReboot) != 0)
    {
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return false;
    }

    utils::Utf8StringBuilder src_path;
    utils::Utf8StringBuilder dst_path;
    if (!utf16_path_to_utf8(src, src_path) || !utf16_path_to_utf8(dst, dst_path))
    {
        return false;
    }

    if ((flags & kMoveFileReplaceExisting) == 0 && ::access(dst_path.get_const_chars(), F_OK) == 0)
    {
        RtSys::set_last_win32_error(os::io_error_internal::kErrorFileExists);
        return false;
    }

    if (::rename(src_path.get_const_chars(), dst_path.get_const_chars()) == 0)
    {
        RtSys::set_last_win32_error(0);
        return true;
    }

    int err = errno;
    if (err == EXDEV && (flags & kMoveFileCopyAllowed) != 0)
    {
        uint32_t copy_flags = (flags & kMoveFileReplaceExisting) != 0 ? 0 : kCopyFileFailIfExists;
        if (!copy_file_contents(src_path.get_const_chars(), dst_path.get_const_chars(), copy_flags))
        {
            return false;
        }
        if (::unlink(src_path.get_const_chars()) != 0)
        {
            set_last_error_from_errno(errno);
            return false;
        }
        RtSys::set_last_win32_error(0);
        return true;
    }

    set_last_error_from_errno(err);
    return false;
}

bool Kernel32::remove_directory_private(const Utf16Char* path)
{
    utils::Utf8StringBuilder utf8_path;
    if (!utf16_path_to_utf8(path, utf8_path))
    {
        return false;
    }
    if (::rmdir(utf8_path.get_const_chars()) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::replace_file_private(vm::RtString* replaced_file_name, vm::RtString* replacement_file_name, vm::RtString* backup_file_name,
                                    int32_t replace_flags, intptr_t exclude, intptr_t reserved)
{
    (void)replace_flags;
    (void)exclude;
    (void)reserved;
    utils::Utf8StringBuilder replaced_path;
    utils::Utf8StringBuilder replacement_path;
    if (!rt_string_path_to_utf8(replaced_file_name, replaced_path) || !rt_string_path_to_utf8(replacement_file_name, replacement_path))
    {
        return false;
    }

    if (backup_file_name != nullptr)
    {
        utils::Utf8StringBuilder backup_path;
        if (!rt_string_path_to_utf8(backup_file_name, backup_path))
        {
            return false;
        }
        (void)::unlink(backup_path.get_const_chars());
        if (::rename(replaced_path.get_const_chars(), backup_path.get_const_chars()) != 0)
        {
            set_last_error_from_errno(errno);
            return false;
        }
        if (::rename(replacement_path.get_const_chars(), replaced_path.get_const_chars()) != 0)
        {
            int err = errno;
            (void)::rename(backup_path.get_const_chars(), replaced_path.get_const_chars());
            set_last_error_from_errno(err);
            return false;
        }
    }
    else if (::rename(replacement_path.get_const_chars(), replaced_path.get_const_chars()) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }

    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::set_file_attributes_private(vm::RtString* name, int32_t attributes)
{
    utils::Utf8StringBuilder utf8_path;
    if (!rt_string_path_to_utf8(name, utf8_path))
    {
        return false;
    }
    struct stat st;
    if (::stat(utf8_path.get_const_chars(), &st) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }

    mode_t mode = st.st_mode;
    if ((static_cast<uint32_t>(attributes) & kFileAttributeReadOnly) != 0)
    {
        mode &= static_cast<mode_t>(~(S_IWUSR | S_IWGRP | S_IWOTH));
    }
    else
    {
        mode |= S_IWUSR;
    }
    if (::chmod(utf8_path.get_const_chars(), mode) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::get_file_attributes_ex_private(vm::RtString* name, uint32_t file_info_level, void* file_info)
{
    return get_file_attributes_ex_private(name != nullptr ? vm::String::get_chars_ptr(name) : nullptr, file_info_level, file_info);
}

bool Kernel32::close_handle(intptr_t handle)
{
    if (handle == 0 || handle == kInvalidHandle)
    {
        RtSys::set_last_win32_error(kErrorInvalidHandle);
        return false;
    }
#if defined(LEANCLR_EXECUTION_FULL)
    if (event_wait::close(handle) || completion_port::close(handle))
#else
    if (close_registered_kernel32_event_handle(handle))
#endif
    {
        RtSys::set_last_win32_error(0);
        return true;
    }
    int32_t error = 0;
    bool ok = os::File::close(handle, &error);
    if (!ok)
    {
        RtSys::set_last_win32_error(error);
    }
    else
    {
        RtSys::set_last_win32_error(0);
    }
    return ok;
}

intptr_t Kernel32::create_file_private(vm::RtString* name, int32_t desired_access, int32_t share_mode, void* security_attributes, int32_t creation_disposition,
                                       int32_t flags_and_attributes, intptr_t template_file)
{
    return create_file_private(name != nullptr ? vm::String::get_chars_ptr(name) : nullptr, desired_access, share_mode, security_attributes,
                               creation_disposition, flags_and_attributes, template_file);
}

intptr_t Kernel32::create_file_private(const Utf16Char* name, int32_t desired_access, int32_t share_mode, void* security_attributes,
                                       int32_t creation_disposition, int32_t flags_and_attributes, intptr_t template_file)
{
    (void)security_attributes;
    (void)template_file;
    int32_t error = 0;
#if defined(LEANCLR_EXECUTION_FULL)
    utils::Utf16StringBuilder normalized;
    if (name)
    {
        for (const auto* cursor = name; *cursor; ++cursor)
        {
            if (*cursor == '\\')
            {
                auto length = static_cast<size_t>(utils::StringUtil::get_utf16chars_length(name));
                normalized.resize(length);
                std::replace_copy(name, name + length, normalized.get_mut_chars(), static_cast<Utf16Char>('\\'), static_cast<Utf16Char>('/'));
                normalized.sure_null_terminator_but_not_append();
                name = normalized.get_const_chars();
                break;
            }
        }
    }
#endif
    intptr_t handle = os::File::open(name, creation_disposition, file_access_from_desired_access(desired_access), share_mode, flags_and_attributes, &error);
    if (handle == os::File::kInvalidHandle)
    {
        RtSys::set_last_win32_error(error);
    }
    else
    {
        RtSys::set_last_win32_error(0);
    }
    return handle;
}

bool Kernel32::delete_file_private(vm::RtString* path)
{
    return delete_file_private(path != nullptr ? vm::String::get_chars_ptr(path) : nullptr);
}

bool Kernel32::delete_file_private(const Utf16Char* path)
{
    utils::Utf8StringBuilder utf8_path;
    if (!utf16_path_to_utf8(path, utf8_path))
    {
        return false;
    }
    int result;
    do
    {
        result = ::unlink(utf8_path.get_const_chars());
    } while (result != 0 && errno == EINTR);
    if (result != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::get_file_attributes_ex_private(const Utf16Char* name, uint32_t file_info_level, void* file_info)
{
    if (file_info_level != 0 || file_info == nullptr)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    utils::Utf8StringBuilder utf8_path;
    if (!utf16_path_to_utf8(name, utf8_path))
    {
        return false;
    }
    struct stat st;
    if (::stat(utf8_path.get_const_chars(), &st) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    Win32FileAttributeData data;
    fill_attribute_data(st, utf8_path.get_const_chars(), data);
    std::memcpy(file_info, &data, sizeof(data));
    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::get_file_information_by_handle(intptr_t h_file, void* file_information)
{
    if (file_information == nullptr || h_file == kInvalidHandle)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    struct stat st;
    if (::fstat(static_cast<int>(h_file), &st) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }
    ByHandleFileInformation data;
    fill_handle_information(st, data);
    std::memcpy(file_information, &data, sizeof(data));
    RtSys::set_last_win32_error(0);
    return true;
}

bool Kernel32::get_file_information_by_handle_ex(intptr_t h_file, int32_t file_information_class, void* file_information, uint32_t buffer_size)
{
    if (file_information == nullptr || h_file == kInvalidHandle)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }
    struct stat st;
    if (::fstat(static_cast<int>(h_file), &st) != 0)
    {
        set_last_error_from_errno(errno);
        return false;
    }

    switch (file_information_class)
    {
    case kFileBasicInfoClass:
    {
        FileBasicInfo info{};
        info.CreationTime = stat_birth_time(st);
        info.LastAccessTime = stat_access_time(st);
        info.LastWriteTime = stat_write_time(st);
        info.ChangeTime = stat_change_time(st);
        info.FileAttributes = attributes_from_stat(st, nullptr);
        return write_sized_file_info(file_information, buffer_size, info);
    }
    case kFileStandardInfoClass:
    {
        FileStandardInfo info{};
#if defined(__APPLE__) || defined(__linux__) || defined(__ANDROID__)
        info.AllocationSize = static_cast<int64_t>(st.st_blocks) * 512;
#else
        info.AllocationSize = static_cast<int64_t>(st.st_size);
#endif
        info.EndOfFile = static_cast<int64_t>(st.st_size);
        info.NumberOfLinks = static_cast<uint32_t>(st.st_nlink);
        info.DeletePending = 0;
        info.Directory = S_ISDIR(st.st_mode) ? 1 : 0;
        return write_sized_file_info(file_information, buffer_size, info);
    }
    case kFileAttributeTagInfoClass:
    {
        FileAttributeTagInfo info{};
        info.FileAttributes = attributes_from_stat(st, nullptr);
        info.ReparseTag = 0;
        return write_sized_file_info(file_information, buffer_size, info);
    }
    default:
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return false;
    }
}

bool Kernel32::set_file_information_by_handle(intptr_t h_file, int32_t file_information_class, void* file_information, uint32_t buffer_size)
{
    if (file_information == nullptr || h_file == kInvalidHandle)
    {
        RtSys::set_last_win32_error(kErrorInvalidParameter);
        return false;
    }

    switch (file_information_class)
    {
    case kFileBasicInfoClass:
    {
        if (buffer_size < sizeof(FileBasicInfo))
        {
            RtSys::set_last_win32_error(kErrorInvalidParameter);
            return false;
        }
        FileBasicInfo info;
        std::memcpy(&info, file_information, sizeof(info));
        return set_file_times_by_handle(static_cast<int>(h_file), info);
    }
    case kFileEndOfFileInfoClass:
    {
        if (buffer_size < sizeof(FileEndOfFileInfo))
        {
            RtSys::set_last_win32_error(kErrorInvalidParameter);
            return false;
        }
        FileEndOfFileInfo info;
        std::memcpy(&info, file_information, sizeof(info));
        if (::ftruncate(static_cast<int>(h_file), static_cast<off_t>(info.EndOfFile)) != 0)
        {
            set_last_error_from_errno(errno);
            return false;
        }
        RtSys::set_last_win32_error(0);
        return true;
    }
    case kFileDispositionInfoClass:
    {
        if (buffer_size < sizeof(FileDispositionInfo))
        {
            RtSys::set_last_win32_error(kErrorInvalidParameter);
            return false;
        }
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return false;
    }
    default:
        RtSys::set_last_win32_error(kErrorCallNotImplemented);
        return false;
    }
}
#endif
} // namespace platform
} // namespace leanclr
