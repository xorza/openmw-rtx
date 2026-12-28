#pragma once

#include <optional>

#include <osg/Vec3f>

namespace osg
{
    class Node;
}

namespace SceneUtil
{
    /// How wide the glowing part of a lamp's model is, as half the longest side of its box, in the space
    /// under `model`'s own transform; or nothing where the model says nothing of it, as a brazier whose
    /// flame is particles over its coals.
    ///
    /// **What glows, or else what the light stands inside.** A lantern's paper states an emission. A street
    /// lamp's glass states none, but the light hangs in it, and a flame is no wider than what holds it: the
    /// smallest shape drawn round the light, so a pole or a stand beside it answers nothing.
    ///
    /// @param anchor where the light hangs, in the same space.
    std::optional<float> glowRadiusOf(const osg::Node& model, const osg::Vec3f& anchor);

    /// Where `light` hangs under `model`, in the space under `model`'s own transform; its origin where it hangs
    /// elsewhere.
    osg::Vec3f anchorUnder(const osg::Node& model, const osg::Node& light);
}
