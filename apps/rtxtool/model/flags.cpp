#include "flags.hpp"

#include <algorithm>
#include <string>
#include <string_view>

#include <components/vitals/flag.hpp>

namespace RtxTool {
const Vitals::Flag* flagNamed(const FlagList flags, const std::string_view name) {
    const auto found
        = std::ranges::find_if(flags, [&](const Vitals::Flag* const flag) { return flag->mName.getText() == name; });
    return found == flags.end() ? nullptr : *found;
}

std::string listFlags(const FlagList flags, const Vitals::Weight weight) {
    std::string list;
    for (const Vitals::Flag* const flag : flags) {
        if (flag->mWeight == weight) {
            list += list.empty() ? "" : ", ";
            list += flag->mName.getText();
        }
    }
    return list;
}
} // namespace RtxTool
