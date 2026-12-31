#include "hash.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <span>
#include <string>

#include <components/common/hash/hashstate.hpp>

namespace Files {
std::array<std::uint64_t, 2> getHash(std::string_view fileName, std::istream& stream) {
    HashState hash;
    try {
        const auto start = stream.tellg();
        const auto exceptions = stream.exceptions();
        stream.exceptions(std::ios_base::badbit);
        while (stream) {
            std::array<char, 4096> value{};
            stream.read(value.data(), value.size());
            const std::streamsize read = stream.gcount();
            if (read == 0) {
                break;
            }
            hash.add(std::span<const char>(value.data(), static_cast<std::size_t>(read)));
        }
        stream.clear();
        stream.exceptions(exceptions);
        stream.seekg(start);
    } catch (const std::exception& e) {
        std::string message = "Error while reading \"";
        message += fileName;
        message += "\" to get hash: ";
        message += e.what();
        throw std::runtime_error(message);
    }
    return hash.getWords();
}
} // namespace Files
