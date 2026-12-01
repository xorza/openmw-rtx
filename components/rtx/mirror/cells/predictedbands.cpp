#include "predictedbands.hpp"

#include <cassert>
#include <cstdint>
#include <mutex>
#include <vector>

namespace Rtx
{
    std::optional<osg::Vec3f>& PredictedBands::centreOf(const Slot slot)
    {
        assert(slot.at() < mCentres.size() && "a slot no view opened");
        assert(!mFree.isFree(slot) && "a slot no view holds");
        return mCentres[slot.at()];
    }

    PredictedBands::Slot PredictedBands::open()
    {
        const std::scoped_lock lock(mMutex);
        if (const Slot spare = mFree.take(); !spare.isNone())
            return spare;
        mCentres.emplace_back();
        return Slot(static_cast<std::uint32_t>(mCentres.size() - 1));
    }

    void PredictedBands::place(const Slot slot, const osg::Vec3f& centre)
    {
        const std::scoped_lock lock(mMutex);
        centreOf(slot) = centre;
    }

    void PredictedBands::clear(const Slot slot)
    {
        const std::scoped_lock lock(mMutex);
        centreOf(slot).reset();
    }

    void PredictedBands::close(const Slot slot)
    {
        const std::scoped_lock lock(mMutex);
        centreOf(slot).reset();
        mFree.free(slot);
    }

    void PredictedBands::collect(std::vector<osg::Vec3f>& into) const
    {
        const std::scoped_lock lock(mMutex);
        for (const std::optional<osg::Vec3f>& centre : mCentres)
            if (centre.has_value())
                into.push_back(*centre);
    }
}
