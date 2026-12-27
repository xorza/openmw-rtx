#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <components/rtx/containers/classanswers.hpp>

#include "surfacedescription.hpp"

namespace osg
{
    class Node;
}

namespace Rtx
{
    struct Shading;

    /// The flipbooks one material holds the frames of, and one node's controllers are read for: a flipbook past
    /// these turns textures that arrive as they are shown.
    inline constexpr std::size_t sFlipbooksMost = 4;

    /// The textures one controller turns a unit of a state set through, a frame at a time, and the unit: the
    /// controller's own list, which stands for as long as the controller does.
    struct Flipbook
    {
        const osg::ref_ptr<osg::Texture2D>* mFrames = nullptr;
        std::size_t mFrameCount = 0;

        /// The texture unit the controller writes, in its own number.
        std::int32_t mUnit = 0;

        std::span<const osg::ref_ptr<osg::Texture2D>> frames() const { return { mFrames, mFrameCount }; }

        bool operator==(const Flipbook& other) const = default;
    };

    /// A flipbook and the map of a surface it turns.
    struct FlippedMap
    {
        Flipbook mFlipbook;
        SurfaceMap mMap = SurfaceMap::Diffuse;

        bool operator==(const FlippedMap& other) const = default;
    };

    /// Finds the flipbooks a node's state-set controllers turn: a `NifOsg::FlipController`'s frames, the sheets of a
    /// `SceneUtil::GlowUpdater`, and those of the controllers a `SceneUtil::CompositeStateSetUpdater` holds, which is
    /// what `NifOsg` hangs on a node of two controllers and more. One per thread (`ClassAnswers`).
    class FlipbookFinder
    {
    public:
        /// The flipbooks of `node`'s update chain and then its cull chain into `into`, none past its room, and how
        /// many.
        std::size_t find(osg::Node& node, std::span<Flipbook> into);

    private:
        /// Whether a callback's class is one that holds a flipbook, so a node's every other callback costs a
        /// pointer compare.
        ClassAnswers<bool, 64> mHolds;
    };

    /// The maps of `described`, the surface `shading` comes to, that the chain's flipbooks turn, root first into
    /// `into`, none past its room, and how many. A flipbook turns the map read at the unit it writes where the texture
    /// its own link states there is the one the surface reads: a link below that states the unit takes it from the
    /// flipbook, as it takes it from any state set above it. Asked of the chain and not of the frames, so a model
    /// read at rest, whose texture need be no frame of its flipbook, answers as the one a clock turns.
    ///
    /// @param flipbooks what every link's `Shading::mFlipbooks` is a run of.
    std::size_t flippedMaps(std::span<const Shading> shading, std::span<const Flipbook> flipbooks,
        const SurfaceDescription& described, std::span<FlippedMap> into);
}
