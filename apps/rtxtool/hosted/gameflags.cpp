#include "gameflags.hpp"

#include <array>

#include <apps/openmw/mwphysics/physicsvitals.hpp>
#include <apps/openmw/mwrender/rtx/frame/videomemoryvitals.hpp>
#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <apps/openmw/mwscript/scriptmanagerimp.hpp>
#include <apps/openmw/mwstate/statemanagerimp.hpp>
#include <apps/rtxtool/model/tourwatch.hpp>
#include <components/lua/scriptscontainer.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/startup/logcounter.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/watch/machine.hpp>
#include <components/vitals/watch/useflags.hpp>

namespace RtxTool {
namespace {
constexpr std::array sFlags{
    &MWRender::sHitch,
    &MWRender::sSlowFrames,
    &MWRender::sStandIn,
    &MWRender::sBelowWant,
    &MWRender::sStarved,
    &MWRender::sRefused,
    &MWRender::sVideoOverBudget,
    &MWRender::sFrameWaited,
    &MWRender::sFrameCrowded,
    &MWRender::sFrameUnnamed,
    &MWRender::sFrameDisk,
    &MWRender::sThreadInPlay,
    &sNotFinite,
    &sCheckFailed,
    &sOutrun,
    &sLegFailed,
    &sGrowth,
    &sPop,
    &sLateStand,
    &sLevelStep,
    &sHeldAtCrossing,
    &sMark,
    &Startup::sLogError,
    &Startup::sLogWarning,
    &Startup::sLogRepeats,
    &Startup::sLogFlood,
    &Resource::sMemoryLow,
    &Resource::sMemoryOut,
    &Resource::sCacheThrash,
    &Vitals::sMachineStalled,
    &Vitals::sVitalsFull,
    &Vitals::sBehindIdle,
    &Vitals::sBehindDisk,
    &Vitals::sOpenedAgain,
    &Nav::sPathsLate,
    &LuaUtil::sLuaFailed,
    &MWScript::sScriptFailed,
    &MWPhysics::sPhysicsBehind,
    &MWState::sSaveSlow,
};
} // namespace

FlagList gameFlags() {
    return sFlags;
}
} // namespace RtxTool
