#include "waterwakes.hpp"

#include <algorithm>

#include <osg/Vec2d>

#include <apps/openmw/mwworld/cellstore.hpp>

#include "ripplerules.hpp"

namespace MWRender
{
    void WaterWakes::add(const MWWorld::Ptr& actor)
    {
        if (std::ranges::find(mActors, MWWorld::ConstPtr(actor)) == mActors.end())
            mActors.emplace_back(actor);
    }

    void WaterWakes::remove(const MWWorld::Ptr& actor)
    {
        std::erase(mActors, MWWorld::ConstPtr(actor));
    }

    void WaterWakes::updatePtr(const MWWorld::Ptr& old, const MWWorld::Ptr& updated)
    {
        if (const auto kept = std::ranges::find(mActors, MWWorld::ConstPtr(old)); kept != mActors.end())
            *kept = updated;
    }

    void WaterWakes::removeCell(const MWWorld::CellStore& cell, const MWWorld::Ptr& player)
    {
        std::erase_if(mActors, [&](const MWWorld::ConstPtr& actor) {
            return actor.isInCell() && actor.getCell() == &cell && actor != player;
        });
    }

    void WaterWakes::strike(const Misc::WorldPosition& at)
    {
        mStrikes.push_back(at);
    }

    bool WaterWakes::beginRings(const WaterState& water, const bool simulated)
    {
        mRings.clear();
        if (!simulated)
            return false;
        if (!water.isShown())
        {
            mStrikes.clear();
            return false;
        }
        return true;
    }

    void WaterWakes::press(const Misc::WorldPosition& at)
    {
        mRings.push_back(WaterRing{ .mAt = osg::Vec2d(at.x(), at.y()), .mSize = sRippleSize });
    }

    void WaterWakes::pressStrikes(const WaterState& water)
    {
        for (const Misc::WorldPosition& strike : mStrikes)
            if (strikesWater(static_cast<float>(strike.z()), water.mHeight))
                press(strike);
        mStrikes.clear();
    }
}
