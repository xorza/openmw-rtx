#include "flipbook.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <osg/Callback>
#include <osg/Image>
#include <osg/Node>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Texture>
#include <osg/ref_ptr>

#include <components/nifosg/controller.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/sceneutil/util.hpp>

#include "shading.hpp"
#include "surfacedescription.hpp"

namespace Rtx
{
    namespace
    {
        Flipbook flipbookOf(const std::vector<osg::ref_ptr<osg::Texture2D>>& frames, const std::int32_t unit)
        {
            return Flipbook{ .mFrames = frames.data(), .mFrameCount = frames.size(), .mUnit = unit };
        }

        /// The flipbook `callback` turns, of no frames where it turns none.
        Flipbook flipbookOf(osg::Callback& callback)
        {
            if (auto* const flip = dynamic_cast<NifOsg::FlipController*>(&callback))
                return flipbookOf(flip->getTextures(), flip->getTexSlot());
            if (const auto* const glow = dynamic_cast<const SceneUtil::GlowUpdater*>(&callback))
                return flipbookOf(glow->getTextures(), glow->getTexUnit());
            return Flipbook{};
        }

        /// The image the texture `stateSet` states at `unit` reads, or null where it states none there.
        const osg::Image* imageStatedAt(const osg::StateSet& stateSet, const std::int32_t unit)
        {
            if (unit < 0)
                return nullptr;
            const osg::StateAttribute* const stated
                = stateSet.getTextureAttribute(static_cast<std::uint32_t>(unit), osg::StateAttribute::TEXTURE);
            const osg::Texture* const texture = stated != nullptr ? stated->asTexture() : nullptr;
            return texture != nullptr ? texture->getImage(0) : nullptr;
        }
    }

    std::size_t FlipbookFinder::find(osg::Node& node, const std::span<Flipbook> into)
    {
        std::size_t count = 0;
        const auto take = [&](osg::Callback& callback) {
            if (const Flipbook found = flipbookOf(callback); found.mFrameCount != 0 && count < into.size())
                into[count++] = found;
        };

        for (osg::Callback* const chain : { node.getUpdateCallback(), node.getCullCallback() })
            for (osg::Callback* callback = chain; callback != nullptr; callback = callback->getNestedCallback())
            {
                const bool holds = mHolds.of(typeid(*callback), [&] {
                    return dynamic_cast<NifOsg::FlipController*>(callback) != nullptr
                        || dynamic_cast<SceneUtil::GlowUpdater*>(callback) != nullptr
                        || dynamic_cast<SceneUtil::CompositeStateSetUpdater*>(callback) != nullptr;
                });
                if (!holds)
                    continue;

                if (auto* const composite = dynamic_cast<SceneUtil::CompositeStateSetUpdater*>(callback))
                {
                    for (std::size_t at = 0; at < composite->getNumControllers(); ++at)
                        take(*composite->getController(at));
                }
                else
                    take(*callback);
            }

        return count;
    }

    std::size_t flippedMaps(const std::span<const Shading> shading, const std::span<const Flipbook> flipbooks,
        const SurfaceDescription& described, const std::span<FlippedMap> into)
    {
        // The bump and the gloss maps are read only beside an environment map (`MaterialResolver::describe`).
        const bool mirrors = described.getTexture(SurfaceMap::Environment) != nullptr;

        std::size_t count = 0;
        for (const Shading& link : shading)
            for (const Flipbook& flipbook : link.mFlipbooks.in(flipbooks))
            {
                if (count == into.size())
                    return count;
                const osg::Image* const stated = imageStatedAt(*link.mStateSet, flipbook.mUnit);
                if (stated == nullptr)
                    continue;
                for (std::size_t at = 0; at < sSurfaceMapCount; ++at)
                {
                    const auto map = static_cast<SurfaceMap>(at);
                    if ((map == SurfaceMap::Bump || map == SurfaceMap::Gloss) && !mirrors)
                        continue;
                    if (described.getTexture(map) == stated && std::cmp_equal(described.getUnit(map), flipbook.mUnit))
                    {
                        into[count++] = FlippedMap{ .mFlipbook = flipbook, .mMap = map };
                        break;
                    }
                }
            }

        return count;
    }
}
