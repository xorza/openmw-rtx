#include "builderror.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace Nav {
std::string_view nameOf(const BuildError error) {
    constexpr std::array<std::string_view, 4> names{ "out of memory", "the ground reaches too far", "too many polygons",
        "Recast failed" };
    return names[static_cast<std::size_t>(error)];
}
} // namespace Nav
