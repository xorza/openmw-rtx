#include "simulationfacts.hpp"

#include <cstdint>
#include <optional>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/actorutil.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/settings/values.hpp>

namespace MWRender
{
    FramePlace placeOf(const MWWorld::Cell& cell)
    {
        if (cell.isExterior())
            return FramePlace{ .mLocation = Location::Exterior, .mRoom = std::nullopt };
        const auto& mood = cell.getMood();
        return FramePlace{
            .mLocation = cell.isQuasiExterior() ? Location::QuasiExterior : Location::Interior,
            .mRoom = cell.isQuasiExterior() ? std::nullopt
                                            : std::optional(ESM::Cell::AMBIstruct{
                                                  .mAmbient = mood.mAmbiantColor,
                                                  .mSunlight = mood.mDirectionalColor,
                                                  .mFog = mood.mFogColor,
                                                  .mFogDensity = mood.mFogDensity,
                                              }),
        };
    }

    SimulationFacts readSimulation()
    {
        // Not `const`: `getTimeManager` is not.
        MWBase::World& simulation = *MWBase::Environment::get().getWorld();
        const MWWorld::Ptr& player = MWMechanics::getPlayer();
        const std::int32_t next = simulation.getNextWeatherScriptId();

        return SimulationFacts{
            .mPlayerPlace = player.isInCell() ? placeOf(*player.getCell()->getCell())
                                              : FramePlace{ .mLocation = Location::Interior, .mRoom = std::nullopt },
            .mPlayerPosition = player.getRefData().getPosition().asVec3(),
            .mGameHour = simulation.getTimeStamp().getHour(),
            .mNightDayMode
            = Settings::game().mDayNightSwitches ? std::optional(simulation.getNightDayMode()) : std::nullopt,
            .mGameTime = simulation.getTimeManager()->getGameTime(),
            .mTimeScale = simulation.getTimeManager()->getGameTimeScale(),
            .mWeatherId = simulation.getCurrentWeatherScriptId(),
            .mNextWeatherId = next < 0 ? std::nullopt : std::optional(next),
            .mWeatherTransition = simulation.getWeatherTransition(),
            .mWindSpeed = simulation.getWindSpeed(),
            .mSky = simulation.getSkyState(),
        };
    }
}
