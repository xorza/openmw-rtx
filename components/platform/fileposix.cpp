#include "file.hpp"

#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <components/files/conversion.hpp>

namespace Platform::File
{

    namespace
    {
        auto getNativeHandle(Handle handle)
        {
            assert(handle != Handle::Invalid);

            return static_cast<std::int32_t>(handle);
        }
    }

    Handle open(const std::filesystem::path& filename)
    {
        // Closed in a child that execs: an archive is held open for the session, and the crash reporter and every
        // tool the game starts would inherit each of them.
        auto handle = ::open(filename.c_str(), O_RDONLY | O_CLOEXEC, 0);
        if (handle == -1)
        {
            throw std::system_error(errno, std::generic_category(),
                std::string("Failed to open '") + Files::pathToUnicodeString(filename) + "' for reading");
        }
        return static_cast<Handle>(handle);
    }

    void close(Handle handle)
    {
        auto nativeHandle = getNativeHandle(handle);

        ::close(nativeHandle);
    }

    std::size_t size(Handle handle)
    {
        // One call, and the handle's position left alone, which other threads read through at once.
        struct stat status{};
        if (::fstat(getNativeHandle(handle), &status) == -1)
            throw std::system_error(errno, std::generic_category(), "An fstat() call failed");
        return static_cast<std::size_t>(status.st_size);
    }

    Result<std::size_t, std::error_code> readAt(
        Handle handle, std::uint64_t offset, void* data, std::size_t size) noexcept
    {
        const auto nativeHandle = getNativeHandle(handle);

        std::size_t done = 0;
        while (done < size)
        {
            const ssize_t amount = ::pread(
                nativeHandle, static_cast<char*>(data) + done, size - done, static_cast<off_t>(offset + done));
            if (amount == -1)
            {
                if (errno == EINTR)
                    continue;
                return Err{ std::error_code(errno, std::generic_category()) };
            }
            if (amount == 0)
                break;
            done += static_cast<std::size_t>(amount);
        }
        return done;
    }

    void makeStandardErrorBinary() {}

    bool namesIgnoreCase()
    {
        return false;
    }

}
