#include "sptfilemanager.hpp"

#include <cstdint>
#include <utility>

#include <components/files/istreamptr.hpp>
#include <components/files/utils.hpp>
#include <components/spt/file.hpp>
#include <components/vfs/manager.hpp>

#include "cachestats.hpp"

namespace Resource {
SptFileManager::SptFileManager(const VFS::Manager* vfs, CacheBudget& budget)
    : GenericBudgetedResourceManager(vfs, budget) {}

Spt::SPTFilePtr SptFileManager::get(VFS::Path::NormalizedView name) {
    return mCache->getOrLoad(name.value(), [&] {
        Files::IStreamPtr stream = mVFS->get(name);
        // What it parses into is its own figures and texts, near enough its bytes.
        const auto read = static_cast<std::uint64_t>(Files::getStreamSizeLeft(*stream));
        return Loaded<Spt::SPTFilePtr>{
            .mValue = Spt::parse(std::move(stream), name.value()),
            .mBytes = read + sizeof(Spt::SPTFile),
        };
    });
}

void SptFileManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const {
    Resource::reportStats("SPT", frameNumber, mCache->getStats(), *stats);
}
} // namespace Resource
