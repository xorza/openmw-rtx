#include "gamereading.hpp"

#include <osg/Vec3d>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwrender/camera.hpp>
#include <apps/openmw/mwrender/renderingmanager.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <components/convert/convert.hpp>

#include "stager.hpp"

namespace RtxTool {
void GameReading::read() {
    MWBase::World& world = *MWBase::Environment::get().getWorld();

    const MWRender::Camera& camera = *world.getRenderingManager()->getCamera();
    mEye = Measures::WorldPosition(Convert::toGlm(camera.getPosition()));
    mForward = Convert::toGlm(camera.getOrient() * osg::Vec3d(0.0, 1.0, 0.0));

    const MWWorld::TimeStamp now = world.getTimeStamp();
    mHour = now.getHour();
    mDay = now.getDay();

    mWeather = Sky::weatherOfScriptId(world.getCurrentWeatherScriptId());
    mArriving = Sky::weatherOfScriptId(world.getNextWeatherScriptId());
    // The factor the weather system counts down from one, so what is noted counts up.
    mCrossed = 1.0f - world.getWeatherTransition();

    Staging::describePause(mPausedBy);
}
} // namespace RtxTool
