#include "drawableposer.hpp"

#include <cstdint>

#include <osg/Drawable>

#include <components/rtx/mirror/reading/mirrorpass.hpp>
#include <components/sceneutil/riggeometry.hpp>

namespace Rtx
{
    DrawablePoser::DrawablePoser(Traversals& traversals)
        : mTraversals(traversals)
    {
        mCull.setFrameStamp(mStamp);
    }

    void DrawablePoser::pose(osg::Drawable& drawable, const osg::FrameStamp& frame)
    {
        if (const auto* rig = as<const SceneUtil::RigGeometry>(mKinds.of(drawable), NodeKind::RigGeometry, drawable);
            rig != nullptr && !rig->hasSkeleton())
            return;

        if (mFrame != frame.getFrameNumber())
        {
            mFrame = frame.getFrameNumber();

            const std::uint32_t number = mTraversals.next();
            mCull.setTraversalNumber(number);
            mStamp->setFrameNumber(number);
            mStamp->setReferenceTime(frame.getReferenceTime());
            mStamp->setSimulationTime(frame.getSimulationTime());
        }

        drawable.accept(mCull);
    }
}
