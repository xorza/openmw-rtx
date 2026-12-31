
#include "conversion.hpp"

#include <components/common/text/conversion.hpp>

std::string Files::pathToUnicodeString(const std::filesystem::path& path) {
    return Common::u8StringToString(path.u8string());
}

std::string Files::pathToUnicodeString(std::filesystem::path&& path) {
    return Common::u8StringToString(path.u8string());
}

std::filesystem::path Files::pathFromUnicodeString(std::string_view path) {
    return Common::stringToU8String(path);
}

std::filesystem::path Files::pathFromUnicodeString(std::string&& path) {
    return Common::stringToU8String(std::move(path));
}

std::filesystem::path Files::pathFromUnicodeString(const char* path) {
    return Common::stringToU8String(path);
}
