#include "rippleemitters.hpp"

#include <algorithm>

#include <osg/Vec2d>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/ripplerules.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <components/misc/worldposition.hpp>

namespace MWRender
{
    void RippleEmitters::add(const MWWorld::Ptr& ptr)
    {
        if (std::find(mEmitters.begin(), mEmitters.end(), ptr) == mEmitters.end())
            mEmitters.push_back(ptr);
    }

    void RippleEmitters::remove(const MWWorld::Ptr& ptr)
    {
        std::erase(mEmitters, MWWorld::ConstPtr(ptr));
    }

    void RippleEmitters::removeCell(const MWWorld::CellStore& cell)
    {
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();
        std::erase_if(mEmitters,
            [&](const MWWorld::ConstPtr& ptr) { return ptr.isInCell() && ptr.getCell() == &cell && ptr != player; });
    }

    void RippleEmitters::splash(const Misc::WorldPosition& at)
    {
        mStrikes.push_back(at);
    }

    void RippleEmitters::update(const WaterState& water, const bool simulated)
    {
        mImpulses.clear();

        // A wake pressed on a frame the simulation stood still on is a ring on a frame the game did
        // not have.
        if (!simulated)
            return;

        if (!water.isShown())
        {
            mStrikes.clear();
            return;
        }

        // The world is asked only where an actor may wade: the strikes need none of it.
        if (!mEmitters.empty())
            pressWakes();

        for (const Misc::WorldPosition& strike : mStrikes)
            if (strikesWater(static_cast<float>(strike.z()), water.mHeight))
                mImpulses.push_back(
                    Rtx::RippleImpulse{ .mAt = osg::Vec2d(strike.x(), strike.y()), .mSize = sRippleSize });

        mStrikes.clear();
    }

    void RippleEmitters::pressWakes()
    {
        const MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr player = MWBase::Environment::get().getWorld()->getPlayerPtr();

        for (MWWorld::ConstPtr& ptr : mEmitters)
        {
            // The player's pointer is fetched afresh, to follow a cell change; every other actor
            // is removed and added again around one by the scene.
            if (ptr == player)
                ptr = player;

            if (!ptr.isInCell())
                continue;

            if (!isWading(world, ptr))
                continue;

            // Every frame and not on a timer, as the rasterizer's own field is pressed: a ring a
            // frame is a wake, and one every second and a half is a row of rings.
            const Misc::WorldPosition& at = ptr.getRefData().getWorldPosition();
            mImpulses.push_back(Rtx::RippleImpulse{ .mAt = osg::Vec2d(at.x(), at.y()), .mSize = sRippleSize });
        }
    }

    void RippleEmitters::clear()
    {
        mEmitters.clear();
        mStrikes.clear();
        mImpulses.clear();
    }
}
