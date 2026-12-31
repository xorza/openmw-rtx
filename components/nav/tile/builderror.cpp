#include "builderror.hpp"

#include <array>
#include <cstddef>
#include <string_view>

namespace Nav {
std::string_view nameOf(const BuildError error) {
    constexpr std::array<std::string_view, 4> names{ "the ground reaches too far", "too many regions",
        "too many corners", "too many polygons" };
    return names[static_cast<std::size_t>(error)];
}
} // namespace Nav
