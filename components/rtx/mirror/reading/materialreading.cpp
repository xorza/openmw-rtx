#include "materialreading.hpp"

#include <cassert>
#include <cstddef>
#include <span>
#include <vector>

#include <osg/Image>
#include <osg/StateSet>

#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/sceneutil/embeddedimage.hpp>

#include "shading.hpp"
#include "surfacedescription.hpp"

namespace Rtx
{
    MaterialReading readShading(std::span<const Shading> shading, ThreadContent& thread)
    {
        if (shading.empty())
            return MaterialReading{};

        MaterialReading reading;
        if (!describeSurface(shading, reading.mDescribed.emplace()))
        {
            reading.mDescribed.reset();
            return reading;
        }

        // Off the description the material is copied from, so the reader walks the texels of
        // exactly the images `describe` would.
        const SurfaceDescription& described = *reading.mDescribed;
        const osg::Image* const diffuse = described.getTexture(SurfaceMap::Diffuse);

        if (described.mAlphaMode == AlphaMode::Blend && diffuse != nullptr
            && !SceneUtil::EmbeddedImage::nameOf(*diffuse).empty())
            reading.mDiffuseFacts = thread.factsOf(*diffuse);

        // And the heights a normal map's relief spans, for every surface whose normal map carries one:
        // a cutout's as well, which `describe` then leaves unread, since the file's facts are kept for
        // every material that names it.
        if (const osg::Image* const normal = described.getTexture(SurfaceMap::Normal);
            described.mNormalHeight && normal != nullptr && !SceneUtil::EmbeddedImage::nameOf(*normal).empty())
            reading.mNormalFacts = thread.factsOf(*normal);

        // And what the `_spec` map's channels mean, which every surface wearing one binds its maps by.
        if (const osg::Image* const specular = described.getTexture(SurfaceMap::Specular);
            specular != nullptr && !SceneUtil::EmbeddedImage::nameOf(*specular).empty())
            reading.mSpecularFacts = thread.factsOf(*specular);

        return reading;
    }

    void chainOf(const std::span<const Shading> shading, std::vector<const osg::StateSet*>& into)
    {
        assert(!animatedThrough(shading) && "a reading of a chain a controller stands on");

        const std::size_t first = into.size();
        for (const Shading& link : shading)
            if (link.mStates)
                into.push_back(link.mStateSet);

        if (into.size() == first && !shading.empty())
            into.push_back(shading.back().mStateSet);
    }
}
