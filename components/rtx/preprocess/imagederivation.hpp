#pragma once

#include <cstddef>
#include <mutex>

#include <osg/ref_ptr>

#include <components/rtx/containers/leasedpool.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>

#include "contentpreprocessor.hpp"

namespace ContentStore
{
    class Store;
}

namespace osg
{
    class Image;
}

namespace Rtx
{
    /// **What the renderer derives of a file where its texels are first read** (`Resource::HeaderDeriver`): its key and
    /// every fact the materials ask (`ContentPreprocessor::derive`), made then by one of a few preprocessors and filed
    /// on the header (`HeaderDerived`), so no thread reads the file again to key it or learn a fact
    /// (`docs/architecture.md`, "A file is keyed once, where its texels are first read"). Each fact is asked through
    /// the store, which may hold it from a session before. Asked from every loader's thread at once.
    class ImageDerivation
    {
    public:
        /// @param store where the facts are found and kept, or null for none.
        /// @param threads how many preprocessors it keeps, the most threads that derive at once: one more waits.
        ImageDerivation(ContentStore::Store* store, std::size_t threads);

        ImageDerivation(const ImageDerivation&) = delete;
        ImageDerivation& operator=(const ImageDerivation&) = delete;
        ~ImageDerivation() = default;

        /// What `texels`, a file's, come to: its key and its facts, which its header is made carrying.
        osg::ref_ptr<const HeaderDerived> derive(const osg::Image& texels);

        /// What every derivation's passes cost since the last take.
        ContentStats takeStats();

    private:
        ContentStore::Store* const mStore;
        LeasedPool<ContentPreprocessor> mPreprocessors;

        /// What the preprocessors' passes cost, summed as each derivation ends.
        std::mutex mStatsMutex;
        ContentStats mStats;
    };
}
