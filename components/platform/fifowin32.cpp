#include "fifo.hpp"

#include <string>
#include <system_error>

#include <components/common/text/conversion.hpp>

namespace Platform::Fifo {
File::Handle openForWriting(const std::filesystem::path& path) {
    throw std::system_error(
        std::make_error_code(std::errc::not_supported),
        std::string("Failed to open '") + Common::u8StringToString(path.u8string())
            + "' for writing: there is no fifo, and no perf to read one, on Windows"
    );
}

void write(File::Handle, const void*, std::size_t) {
    throw std::system_error(
        std::make_error_code(std::errc::not_supported),
        "a write to a fifo on Windows, where `openForWriting` hands out no handle"
    );
}
} // namespace Platform::Fifo
