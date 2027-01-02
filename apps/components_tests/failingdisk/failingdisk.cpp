#include "failingdisk.hpp"

#include <array>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>

#include <dlfcn.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>

namespace FailingDisk {
namespace {
/// What the calls below read: they are the C library's by their names, so nothing can be handed to them.
struct State {
    /// Whole before `mStands` is set, and let alone until it is not.
    std::string mFolder;
    std::uint64_t mAt = 0;
    std::int32_t mError = 0;
    FailsAfter mAfter = FailsAfter::Nothing;

    std::atomic<bool> mStands{ false };
    std::atomic<std::uint64_t> mCalls{ 0 };
};

State sState;

/// Whether the call now made of `path` is one to fail.
bool failsOn(const std::string_view path) {
    if (!sState.mStands.load(std::memory_order_acquire) || !path.starts_with(sState.mFolder)) {
        return false;
    }
    const std::uint64_t call = sState.mCalls.fetch_add(1) + 1;
    return call == sState.mAt || (call > sState.mAt && sState.mAfter == FailsAfter::Everything);
}

bool failsOn(const std::int32_t descriptor) {
    if (!sState.mStands.load(std::memory_order_acquire)) {
        return false;
    }
    std::array<char, 4096> path{};
    const ssize_t length = ::readlink(std::format("/proc/self/fd/{}", descriptor).c_str(), path.data(), path.size());
    return length > 0 && failsOn(std::string_view(path.data(), static_cast<std::size_t>(length)));
}

std::int32_t fail() {
    errno = sState.mError;
    return -1;
}

/// The C library's own function of this name.
template <class Function>
Function* next(const char* const name) {
    return reinterpret_cast<Function*>(::dlsym(RTLD_NEXT, name));
}
} // namespace

Fault::Fault(
    const std::filesystem::path& folder,
    const std::uint64_t at,
    const std::errc error,
    const FailsAfter after
) {
    assert(!sState.mStands && "one fault at a time");
    assert(at > 0 && "the calls are counted from one");
    sState.mFolder = std::filesystem::canonical(folder).native();
    sState.mAt = at;
    sState.mError = static_cast<std::int32_t>(error);
    sState.mAfter = after;
    sState.mCalls = 0;
    sState.mStands.store(true, std::memory_order_release);
}

Fault::~Fault() {
    sState.mStands = false;
}

bool Fault::hasFailed() const {
    return sState.mCalls >= sState.mAt;
}
} // namespace FailingDisk

// Each stands in the C library's place for the whole program, so its name, its signature and its variable arguments
// are the library's.
// NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,cert-dcl50-cpp,readability-inconsistent-declaration-parameter-name)
extern "C" {
std::int32_t open(const char* path, std::int32_t flags, ...) {
    static auto* const real = FailingDisk::next<std::int32_t(const char*, std::int32_t, ...)>("open");
    std::va_list rest;
    va_start(rest, flags);
    const mode_t mode = (flags & O_CREAT) != 0 ? va_arg(rest, mode_t) : 0;
    va_end(rest);
    return FailingDisk::failsOn(std::string_view(path)) ? FailingDisk::fail() : real(path, flags, mode);
}

/// What the C library's checks (`_FORTIFY_SOURCE`) turn an open with no mode into.
// NOLINTNEXTLINE(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)
std::int32_t __open_2(const char* path, std::int32_t flags) {
    // With a mode, or the header turns this into a call of itself.
    return open(path, flags, 0);
}

std::int32_t close(std::int32_t descriptor) {
    static auto* const real = FailingDisk::next<std::int32_t(std::int32_t)>("close");
    // What a close can report is a write the system put off.
    const bool fails = (::fcntl(descriptor, F_GETFL) & O_ACCMODE) != O_RDONLY && FailingDisk::failsOn(descriptor);
    const std::int32_t closed = real(descriptor);
    return fails ? FailingDisk::fail() : closed;
}

ssize_t read(std::int32_t descriptor, void* into, std::size_t size) {
    static auto* const real = FailingDisk::next<ssize_t(std::int32_t, void*, std::size_t)>("read");
    return FailingDisk::failsOn(descriptor) ? FailingDisk::fail() : real(descriptor, into, size);
}

ssize_t pread(std::int32_t descriptor, void* into, std::size_t size, off_t offset) {
    static auto* const real = FailingDisk::next<ssize_t(std::int32_t, void*, std::size_t, off_t)>("pread");
    return FailingDisk::failsOn(descriptor) ? FailingDisk::fail() : real(descriptor, into, size, offset);
}

/// What the same checks turn a read into where they know the room it reads into. The reserved names are the library's.
// NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)
ssize_t __read_chk(std::int32_t descriptor, void* into, std::size_t size, std::size_t /*room*/) {
    return read(descriptor, into, size);
}

ssize_t __pread_chk(
    std::int32_t descriptor,
    void* into,
    std::size_t size,
    off_t offset,
    std::size_t /*room*/
) {
    return pread(descriptor, into, size, offset);
}

// NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp)

ssize_t preadv2(std::int32_t descriptor, const iovec* into, std::int32_t count, off_t offset, std::int32_t flags) {
    static auto* const real
        = FailingDisk::next<ssize_t(std::int32_t, const iovec*, std::int32_t, off_t, std::int32_t)>("preadv2");
    return FailingDisk::failsOn(descriptor) ? FailingDisk::fail() : real(descriptor, into, count, offset, flags);
}

ssize_t write(std::int32_t descriptor, const void* from, std::size_t size) {
    static auto* const real = FailingDisk::next<ssize_t(std::int32_t, const void*, std::size_t)>("write");
    if (!FailingDisk::failsOn(descriptor)) {
        return real(descriptor, from, size);
    }
    std::ignore = real(descriptor, from, size / 2);
    return FailingDisk::fail();
}

std::int32_t fsync(std::int32_t descriptor) {
    static auto* const real = FailingDisk::next<std::int32_t(std::int32_t)>("fsync");
    return FailingDisk::failsOn(descriptor) ? FailingDisk::fail() : real(descriptor);
}

std::int32_t rename(const char* from, const char* to) noexcept {
    static auto* const real = FailingDisk::next<std::int32_t(const char*, const char*)>("rename");
    return FailingDisk::failsOn(std::string_view(from)) ? FailingDisk::fail() : real(from, to);
}
}
// NOLINTEND(cppcoreguidelines-pro-type-vararg,cert-dcl50-cpp,readability-inconsistent-declaration-parameter-name)
