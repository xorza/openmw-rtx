#include "imagederivation.hpp"

#include <memory>
#include <mutex>
#include <utility>

#include <osg/Image>

#include <components/contentstore/store.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>

namespace Rtx
{
    ImageDerivation::ImageDerivation(ContentStore::Store* const store, const std::size_t threads)
        : mStore(store)
        , mPreprocessors(threads)
    {
    }

    osg::ref_ptr<const HeaderDerived> ImageDerivation::derive(const osg::Image& texels)
    {
        const LeasedPool<ContentPreprocessor>::Lease preprocessor
            = mPreprocessors.take([&] { return std::make_unique<ContentPreprocessor>(mStore); });

        // From the texels in hand, before the manager makes the header: the read is this one.
        const osg::ref_ptr<const HeaderDerived> derived = new HeaderDerived(preprocessor->derive(texels));
        // **The scratch given back after each**, which a pool of idle preprocessors would otherwise hold for the
        // session at the largest file each met.
        preprocessor->letGoTexelScratch();

        const ContentStats stats = preprocessor->takeStats();
        const std::scoped_lock lock(mStatsMutex);
        mStats += stats;
        return derived;
    }

    ContentStats ImageDerivation::takeStats()
    {
        const std::scoped_lock lock(mStatsMutex);
        return std::exchange(mStats, ContentStats{});
    }
}
