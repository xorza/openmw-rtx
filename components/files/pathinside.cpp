#include "pathinside.hpp"

#include <algorithm>
#include <cstddef>

#include "conversion.hpp"

std::optional<std::filesystem::path> Files::pathInside(
    const std::filesystem::path& folder,
    const std::string_view name
) {
    std::filesystem::path inside;
    bool named = false;
    for (std::size_t at = 0; at <= name.size();) {
        const std::size_t end = std::min(name.find_first_of("/\\", at), name.size());
        const std::string_view part = name.substr(at, end - at);
        at = end + 1;

        named = !part.empty() && part != "." && part != "..";
        if (named) {
            const std::filesystem::path step = pathFromUnicodeString(part);
            // A drive on Windows, which would take the place of all before it.
            if (step.has_root_path()) {
                return std::nullopt;
            }
            inside /= step;
        } else if (part == "..") {
            if (inside.empty()) {
                return std::nullopt;
            }
            inside = inside.parent_path();
        }
    }

    if (!named) {
        return std::nullopt;
    }
    return folder / inside;
}
