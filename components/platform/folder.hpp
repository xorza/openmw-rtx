#pragma once

#include <cstdint>
#include <filesystem>
#include <system_error>
#include <vector>

#include <components/common/language/result.hpp>

namespace Platform {
/// Every entry of `folder`, listed whole before the caller acts on any of them, or the system's error where
/// the folder could not be opened or the listing broke off: a caller that removes what it lists
/// then removes from a list and not from under an iterator, which may or may not visit what
/// follows a removal. **Stepped by `increment` and its error code**, because a range-for over a
/// `directory_iterator` takes the error code at the start alone, and its every step throws.
Result<std::vector<std::filesystem::directory_entry>, std::error_code> listFolder(const std::filesystem::path& folder);

/// What one `removeSome` took away.
struct RemovedSome {
    /// Files and links removed, and folders removed once nothing stood in them.
    std::uint32_t mFiles = 0;
    std::uint32_t mFolders = 0;

    /// Whether the folder itself is gone, removed here or not there to begin with.
    bool mGone = false;
};

/// **One bounded step of a folder's removal**: removes at most `most` files and emptied folders under `folder`,
/// depth first and `folder` the last, listing no more than it may remove at each folder on the way down, so a
/// caller that has other work removes a tree of any size a step at a time and can stop between two. A link is
/// removed and never followed. What will not go is left: a step that removed nothing and left the folder
/// standing will remove nothing the next time either. A folder `sRemoveDepthMost` folders under the one asked
/// is left as well, and so each folder it stands in.
RemovedSome removeSome(const std::filesystem::path& folder, std::uint32_t most);

/// How many folders deep `removeSome` goes, the one asked the first: past any tree the fork lays out.
inline constexpr std::uint32_t sRemoveDepthMost = 16;
} // namespace Platform
