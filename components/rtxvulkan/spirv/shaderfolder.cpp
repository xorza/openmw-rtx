#include "shaderfolder.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>

#include <components/common/language/result.hpp>
#include <components/crashcatcher/notes/inputerror.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>

#include "spirvfile.hpp"

namespace RtxVulkan {
ShaderFolder::ShaderFolder(Disk::FileSystem& disk, const std::filesystem::path& folder, const bool census) {
    const Result<std::vector<Disk::Entry>, std::error_code> listed = disk.list(folder);
    if (!listed.isOk()) {
        throw Crash::InputError("cannot list the shaders in " + spelledPath(folder));
    }

    std::vector<std::filesystem::path> files;
    for (const Disk::Entry& entry : listed.value()) {
        if (entry.mKind == Disk::Entry::Kind::File && entry.mPath.extension() == ".spv") {
            files.push_back(entry.mPath);
        }
    }
    // By the names `ShaderSet::find` compares, which a path's own order need not be on every system.
    std::ranges::sort(files, {}, [](const std::filesystem::path& file) { return spelledPath(file.filename()); });

    std::vector<std::size_t> starts;
    starts.reserve(files.size() + 1);
    mNames.reserve(files.size());
    for (const std::filesystem::path& file : files) {
        const std::vector<std::uint32_t> words = readSpirv(disk, file);
        mNames.push_back(spelledPath(file.filename()));
        starts.push_back(mWords.size());
        mWords.insert(mWords.end(), words.begin(), words.end());
    }
    starts.push_back(mWords.size());

    // The spans last, once the words stop moving.
    mModules.reserve(files.size());
    for (std::size_t at = 0; at < files.size(); ++at) {
        mModules.push_back(
            Rtx::ShaderModule{
                .mName = mNames[at], .mWords = std::span(mWords).subspan(starts[at], starts[at + 1] - starts[at]) }
        );
    }

    mSet = Rtx::ShaderSet{ .mModules = mModules, .mDigest = Rtx::digestShaders(mModules), .mCensus = census };
}
} // namespace RtxVulkan
