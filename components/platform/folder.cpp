#include "folder.hpp"

#include <cassert>
#include <cstdint>
#include <system_error>

namespace Platform
{
    namespace
    {
        /// Whether `folder`, `depth` under the one asked, went, its removals counted into `removed` up to `most`.
        bool removeUnder(const std::filesystem::path& folder, const std::uint32_t depth, const std::uint32_t most,
            RemovedSome& removed)
        {
            const auto left = [&] { return most - (removed.mFiles + removed.mFolders); };

            // Listed before anything is removed, as `listFolder` lists, and no more than this step may remove.
            const std::uint32_t asked = left();
            std::vector<std::filesystem::directory_entry> entries;
            std::error_code error;
            for (std::filesystem::directory_iterator entry(folder, error), end;
                !error && entry != end && entries.size() < asked; entry.increment(error))
                entries.push_back(*entry);
            if (error)
                return false;

            for (const std::filesystem::directory_entry& entry : entries)
            {
                if (left() == 0)
                    return false;
                std::error_code failed;
                const std::filesystem::file_status status = entry.symlink_status(failed);
                if (!failed && status.type() == std::filesystem::file_type::directory)
                {
                    if (depth + 1 < sRemoveDepthMost)
                        removeUnder(entry.path(), depth + 1, most, removed);
                }
                else if (std::filesystem::remove(entry.path(), failed))
                    ++removed.mFiles;
            }

            // A listing as long as was asked may have left entries unlisted, which the next step finds.
            if (entries.size() == asked || left() == 0 || !std::filesystem::remove(folder, error))
                return false;
            ++removed.mFolders;
            return true;
        }
    }

    RemovedSome removeSome(const std::filesystem::path& folder, const std::uint32_t most)
    {
        assert(most > 0 && "a step that may remove nothing");
        RemovedSome removed;
        std::error_code failed;
        if (std::filesystem::symlink_status(folder, failed).type() == std::filesystem::file_type::not_found)
            removed.mGone = true;
        else
            removed.mGone = removeUnder(folder, 0, most, removed);
        return removed;
    }

    std::optional<std::vector<std::filesystem::directory_entry>> listFolder(const std::filesystem::path& folder)
    {
        std::vector<std::filesystem::directory_entry> entries;
        std::error_code error;
        for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end;
            entry.increment(error))
            entries.push_back(*entry);
        if (error)
            return std::nullopt;
        return entries;
    }
}
