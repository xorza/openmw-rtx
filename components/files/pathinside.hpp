#pragma once

#include <filesystem>
#include <optional>
#include <string_view>

namespace Files {
/// Where the file an archive calls `name`, in UTF-8 and parted by either slash, stands under `folder`, a name that
/// begins at a root as one that does not; or nothing where the name leads out of `folder` or names a folder. **An
/// archive is free to hold such a name**, so a program that unpacks one asks here for every path it writes.
std::optional<std::filesystem::path> pathInside(const std::filesystem::path& folder, std::string_view name);
} // namespace Files
