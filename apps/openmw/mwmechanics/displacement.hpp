#pragma once

#include <optional>

#include <osg/Vec3f>

namespace MWMechanics {
/// Tells an actor that something else moved, as a door it steps back from, from one that walked.
class Displacement {
public:
    /// Whether the actor, now at `position`, stands farther from where it last was than it can have walked.
    /// @param tolerance no less than twice what it walks in the frame that begins.
    bool update(const osg::Vec3f& position, float tolerance);

    /// Forgets where it was.
    void clear() { mLast.reset(); }

private:
    struct Last {
        osg::Vec3f mPosition;
        float mTolerance;

        /// The one of the frame before: physics on its own thread shows a frame's walk a frame late.
        float mToleranceBefore;
    };

    std::optional<Last> mLast;
};
} // namespace MWMechanics
