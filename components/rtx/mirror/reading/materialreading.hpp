#pragma once

#include <optional>
#include <span>
#include <vector>

#include <components/rtx/image/imagefacts.hpp>

#include "surfacedescription.hpp"

namespace osg
{
    class StateSet;
}

namespace Rtx
{
    struct Shading;
    struct ThreadContent;

    /// What a chain of state sets says a surface is, read where the chain is and adopted where the
    /// scene is. Everything here points into the state sets it was read from, so a reading is good
    /// for as long as the model that carries them stands. **No key**: the frame keys a reading as
    /// it adopts it, off the chain `chainOf` kept beside it, with the walk's own `ChainKeys`.
    struct MaterialReading
    {
        /// What the content said, or nothing where nothing did.
        std::optional<SurfaceDescription> mDescribed{};

        /// What the diffuse map's texels say — asked by the reader for the surfaces the answer
        /// changes, a blended one, and left unset for every other, so the frame asks nothing of it.
        std::optional<ImageFacts> mDiffuseFacts{};

        /// What the normal map's texels say, for a surface whose normal map's alpha is a height: the
        /// heights its relief spans.
        std::optional<ImageFacts> mNormalFacts{};

        /// What the `_spec` map's texels say, for a surface that wears one: what its channels mean
        /// (`SpecularLayout`), which binds the surface's maps.
        std::optional<ImageFacts> mSpecularFacts{};

        /// Whether the reader laid upstream's groundcover override over `mDescribed`
        /// (`CellReader::readModel`), which no state set of the chain states: the frame keys it
        /// apart, since the same chain read as a static wears another material.
        bool mGroundcover = false;
    };

    /// Reads the chain of state sets in force at a drawable, for a thread that has no scene to
    /// resolve into. `MaterialResolver::resolve` is the same reading followed by `MaterialResolver::adopt`.
    ///
    /// @param thread that thread's own content, whose image facts are read.
    MaterialReading readShading(std::span<const Shading> shading, ThreadContent& thread);

    /// Appends to `into` what the frame keys a reading of `shading` on (`ChainKeys::keyOf`): the
    /// links that state anything, root first, or the nearest link alone where none does, as
    /// `Shading::materialKey` keys an undescribed surface. Nothing for an empty chain. A chain
    /// with a controller's link on it is the walk's to key, and no reading's.
    void chainOf(std::span<const Shading> shading, std::vector<const osg::StateSet*>& into);
}
