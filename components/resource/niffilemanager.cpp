#include "niffilemanager.hpp"

#include <cstdint>

#include <components/files/istreamptr.hpp>
#include <components/files/utils.hpp>
#include <components/vfs/manager.hpp>

#include "entrybytes.hpp"
#include "objectcache.hpp"

namespace Resource
{

    NifFileManager::NifFileManager(
        const VFS::Manager* vfs, CacheBudget& budget, const ToUTF8::StatelessUtf8Encoder* encoder)
        : ResourceManager(vfs, budget)
        , mEncoder(encoder)
    {
    }

    NifFileManager::~NifFileManager() = default;

    Nif::NIFFilePtr NifFileManager::get(VFS::Path::NormalizedView name)
    {
        return mCache->getOrLoad(name.value(), [&] {
            auto file = std::make_shared<Nif::NIFFile>(name);
            Nif::Reader reader(*file, mEncoder);
            Files::IStreamPtr stream = mVFS->get(name);
            // What the file parses into is its records: the arrays they read, near enough its own bytes, and the
            // records themselves beside them, which nothing else counts.
            const auto read = static_cast<std::uint64_t>(Files::getStreamSizeLeft(*stream));
            reader.parse(std::move(stream));
            const std::uint64_t bytes = read + recordBytes(*file);
            return Loaded<Nif::NIFFilePtr>{ .mValue = std::move(file), .mBytes = bytes };
        });
    }

    void NifFileManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const
    {
        Resource::reportStats("Nif", frameNumber, mCache->getStats(), *stats);
    }

}
