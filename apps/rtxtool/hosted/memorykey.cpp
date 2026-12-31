#include "memorykey.hpp"

#include <ostream>

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>

#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/openmw/mwrender/rtx/world/worldmirror.hpp>
#include <apps/rtxtool/model/placereport.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/startup/logging.hpp>

namespace RtxTool {
void MemoryKey::listen() {
    if (mEnd.wentDown(SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_END])) {
        mAsked = true;
    }
}

void MemoryKey::answer(const MWRender::FrameContext& context) {
    if (!mAsked) {
        return;
    }

    mAsked = false;
    Startup::getRawStdout() << "# memory\n  scene  " << Rtx::describeSceneHeld(context.mBackend.getSceneStats()) << '\n'
                            << Rtx::describeMemory(context.mBackend.getMemoryReport())
                            << describeHostHeld(context.mMirror.getContentMemory()) << std::flush;
}
} // namespace RtxTool
