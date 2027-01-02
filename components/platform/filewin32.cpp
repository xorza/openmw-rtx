#include "file.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <system_error>

#include <fcntl.h>
#include <io.h>

#include "windows.hpp"

namespace Platform::File {
namespace {
auto getNativeHandle(Handle handle) {
    assert(handle != Handle::Invalid);

    return reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(handle));
}
} // namespace

Result<Handle, std::error_code> open(const std::filesystem::path& filename) {
    // Shared as a POSIX system shares it: an archive held open for its entries' reads is written by its own tool.
    HANDLE handle = CreateFileW(
        filename.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        0, nullptr
    );
    if (handle == INVALID_HANDLE_VALUE) {
        return Err{ std::error_code(static_cast<std::int32_t>(GetLastError()), std::system_category()) };
    }
    return static_cast<Handle>(reinterpret_cast<std::intptr_t>(handle));
}

void close(Handle handle) {
    auto nativeHandle = getNativeHandle(handle);
    CloseHandle(nativeHandle);
}

Result<std::uint64_t, std::error_code> size(Handle handle) noexcept {
    const auto nativeHandle = getNativeHandle(handle);
    LARGE_INTEGER li;
    if (!GetFileSizeEx(nativeHandle, &li)) {
        return Err{ std::error_code(static_cast<std::int32_t>(GetLastError()), std::system_category()) };
    }

    return static_cast<std::uint64_t>(li.QuadPart);
}

Result<std::size_t, std::error_code> readAt(
    Handle handle,
    std::uint64_t offset,
    void* data,
    std::size_t size
) noexcept {
    const auto nativeHandle = getNativeHandle(handle);

    std::size_t done = 0;
    while (done < size) {
        // A handle opened without `FILE_FLAG_OVERLAPPED` reads at the structure's offset and returns once it has.
        // One call takes a `DWORD` of bytes at most, so a larger read is several.
        const std::uint64_t from = offset + done;
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(from & 0xFFFFFFFFu);
        at.OffsetHigh = static_cast<DWORD>(from >> 32);
        const auto asked = static_cast<DWORD>(std::min<std::size_t>(size - done, std::numeric_limits<DWORD>::max()));
        DWORD bytesRead{};
        if (!ReadFile(nativeHandle, static_cast<char*>(data) + done, asked, &bytesRead, &at)) {
            const DWORD error = GetLastError();
            if (error == ERROR_HANDLE_EOF) {
                break;
            }
            return Err{ std::error_code(static_cast<std::int32_t>(error), std::system_category()) };
        }
        if (bytesRead == 0) {
            break;
        }
        done += bytesRead;
    }
    return done;
}

CachedRead readCachedAt(Handle, std::uint64_t, void*, std::size_t) noexcept {
    return {};
}

void makeStandardErrorBinary() {
    static_cast<void>(_setmode(_fileno(stderr), _O_BINARY));
}

bool namesIgnoreCase() {
    return true;
}
} // namespace Platform::File
