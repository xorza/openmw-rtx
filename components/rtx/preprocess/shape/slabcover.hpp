#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <osg/Vec2d>
#include <osg/Vec3d>
#include <osg/Vec3f>

namespace Rtx
{
    /// Whether a triangle has a surface standing over every point of it: for each point, one of a set
    /// of triangles met along the triangle's normal within a reach on either side. What `ShapeFold`
    /// asks before it lets a wall of a pocket go, so that nothing it drops leaves a hole: every point
    /// of the wall still has a surface a few units off to stand for it.
    ///
    /// **Exact, not sampled**: each covering triangle is clipped to the slab the reach spans and its
    /// outline taken off the triangle's on its plane, the remainder kept as convex pieces. A convex
    /// polygon less a convex polygon is the piece outside each of the second's edges in turn, each
    /// edge cutting what the edges before it left inside, as Sutherland and Hodgman's reentrant
    /// clipper (1974) cuts a polygon one edge at a time.
    class SlabCover
    {
    public:
        /// Whether `candidates` cover triangle `t` of `indices` over `positions` along its normal
        /// within `reach` on either side. `t` has an area and is not among `candidates`. A candidate
        /// standing edge on to `t`'s plane covers none of it. False where the remainder would split
        /// into more than `sPieces` pieces, so a cover that cuts the triangle that finely never lets
        /// it go.
        bool covers(std::span<const osg::Vec3f> positions, std::span<const std::uint32_t> indices, std::uint32_t t,
            std::span<const std::uint32_t> candidates, float reach);

        /// The most pieces the uncovered remainder is held in. A cover is a few walls across, which
        /// cut a triangle into a handful.
        static constexpr std::size_t sPieces = 256;

    private:
        /// The uncovered remainder, convex pieces in the triangle's plane laid end to end, and the
        /// start of each with a trailing end; and the pieces a cut makes of them.
        std::vector<osg::Vec2d> mCorners;
        std::vector<std::uint32_t> mStarts;
        std::vector<osg::Vec2d> mNextCorners;
        std::vector<std::uint32_t> mNextStarts;

        /// A covering triangle clipped to the slab, in the plane, and a clip's two buffers.
        std::vector<osg::Vec2d> mCover;
        std::vector<osg::Vec3d> mSlab;
        std::vector<osg::Vec3d> mSlabNext;

        /// A piece as the cover's edges cut it: what is left inside the edges so far, what the next
        /// edge leaves inside, and what it cuts off outside.
        std::vector<osg::Vec2d> mInside;
        std::vector<osg::Vec2d> mInsideNext;
        std::vector<osg::Vec2d> mOutside;
    };
}
