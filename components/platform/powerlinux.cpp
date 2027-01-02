#include "power.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <components/common/language/result.hpp>

#include "folder.hpp"
#include "kernelfilelinux.hpp"
#include "linuxtext.hpp"

namespace Platform {
namespace {
/// Every attribute read here is a word; sysfs allows one a page.
using Attribute = std::array<char, 4096>;

std::string attributeOf(const std::filesystem::path& supply, const char* const name) {
    Attribute buffer{};
    return std::string(KernelFile::read((supply / name).c_str(), buffer).value_or(std::string_view{}));
}
} // namespace

Power power() {
    Power found;

    const Result<std::vector<std::filesystem::directory_entry>, std::error_code> listed
        = listFolder("/sys/class/power_supply");
    if (listed.isOk()) {
        std::vector<LinuxText::PowerSupply> supplies;
        for (const std::filesystem::directory_entry& entry : listed.value()) {
            supplies.push_back(
                {
                    .mType = attributeOf(entry.path(), "type"),
                    .mScope = attributeOf(entry.path(), "scope"),
                    .mOnline = attributeOf(entry.path(), "online"),
                }
            );
        }
        found.mOnBattery = LinuxText::onBattery(supplies);
    }

    Attribute buffer{};
    if (const std::optional<std::string_view> profile = KernelFile::read("/sys/firmware/acpi/platform_profile", buffer);
        profile.has_value()) {
        found.mHeldBack = LinuxText::isHeldBack(*profile);
    }
    return found;
}
} // namespace Platform
