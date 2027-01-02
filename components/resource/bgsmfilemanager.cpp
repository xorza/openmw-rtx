#include "bgsmfilemanager.hpp"

#include <cstddef>
#include <cstdint>
#include <utility>

#include <components/bgsm/file.hpp>
#include <components/files/istreamptr.hpp>
#include <components/files/utils.hpp>
#include <components/vfs/manager.hpp>

#include "cachestats.hpp"

namespace Resource {

BgsmFileManager::BgsmFileManager(const VFS::Manager* vfs, CacheBudget& budget)
    : GenericBudgetedResourceManager(vfs, budget) {}

Bgsm::MaterialFilePtr BgsmFileManager::get(VFS::Path::NormalizedView name) {
    return mCache->getOrLoad(name.value(), [&] {
        Files::IStreamPtr stream = mVFS->get(name);
        // Its texts are most of the file, and its figures the struct.
        const auto read = static_cast<std::uint64_t>(Files::getStreamSizeLeft(*stream));
        Bgsm::MaterialFilePtr file = Bgsm::parse(std::move(stream));
        const std::size_t figures
            = file->mShaderType == Bgsm::ShaderType::Lighting ? sizeof(Bgsm::BGSMFile) : sizeof(Bgsm::BGEMFile);
        return Loaded<Bgsm::MaterialFilePtr>{ .mValue = std::move(file), .mBytes = read + figures };
    });
}

void BgsmFileManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const {
    Resource::reportStats("BSShader Material", frameNumber, mCache->getStats(), *stats);
}

} // namespace Resource
