#pragma once

#include <osg/Node>

#include <components/rtx/mirror/cells/cellstreamer.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>

namespace Rtx::Testing
{
    /// The world's walk with its ring collected inside it, as `MWRender::WorldMirror::mirror` makes it.
    inline ExtractionStats walkWorld(
        SceneExtractor& extractor, const osg::Node& root, const WalkTold& told, CellStreamer& ring)
    {
        SceneExtractor::WorldWalk walk(extractor, root, 0, told);
        ring.collect(told.mFrame, told.mEye);
        return walk.close();
    }

    /// A world let go of, as `MWRender::WorldMirror::detach` does.
    inline Retirement detachWorld(SceneExtractor& extractor, CellStreamer& ring)
    {
        ring.follow(WorldAround{});
        extractor.openDetach();
        ring.releaseHolds();
        return extractor.closeDetach();
    }
}
