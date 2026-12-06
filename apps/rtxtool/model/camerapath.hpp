#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include <components/misc/worldposition.hpp>

namespace RtxTool
{
    /// One place a camera's path passes through. Where the eye goes, and nothing of when: that is a track's
    /// (`KeyTiming`).
    struct PathPoint
    {
        Misc::WorldPosition mEye;

        /// Whether the camera stands still here, as on either side of a hold. A path's first and
        /// last points always do.
        bool mRests = false;
    };

    /// The line a take's eye flies along: through every key's eye, smooth where it passes one and broken where it
    /// stands still, and measured by its length.
    ///
    /// A centripetal Catmull-Rom spline (Yuksel, Schaefer and Keyser, 2011): knots spaced by the square root of the
    /// distance between two eyes, the member of the family that neither cusps nor loops inside a segment. Each
    /// segment is the cubic Hermite between its two eyes with that spline's tangents, scaled to its knot interval.
    ///
    /// Broken where the eye stands still: a take's first and last key, a key that rests, either side of a segment
    /// that goes nowhere. The curve leaves or reaches such a key along the chord, as though an eye stood mirrored
    /// beyond it, which is the tangent a flight from rest would take.
    ///
    /// By length and not the cubic's own parameter, which runs faster on the straights while a camera at one speed
    /// covers equal lengths in equal times. A length is the integral of the speed, Gauss–Legendre over halves until
    /// two estimates agree to `sLengthTolerance`; a point at a length is found by Newton's method on that integral,
    /// kept inside the bracket its own steps narrow.
    class CameraPath
    {
    public:
        /// How closely two estimates of a length agree before one is taken, in world units: a
        /// hundred-millionth of one against segments thousands long.
        static constexpr double sLengthTolerance = 1e-8;

        /// Through `points`' eyes, in order, one at the least.
        explicit CameraPath(std::span<const PathPoint> points);

        /// The segments, one fewer than the keys.
        std::size_t getSegments() const { return mSegments.size(); }

        /// The length of the `segment`th, from key `segment` to the next, in world units. Nought
        /// for one that goes nowhere.
        double getLength(std::size_t segment) const { return mSegments[segment].mLength; }

        /// The points as they were given, in order: each one's eye, and whether it was told to rest, which a
        /// track's facing and hour stop at as its eye does (`restsAt` is where the eye stands still, told or not).
        std::span<const PathPoint> getPoints() const { return mPoints; }

        /// Whether the eye stands still at the `key`th: an end of the take, a key that rests, or one
        /// beside a segment that goes nowhere.
        bool restsAt(std::size_t key) const { return mRests[key] != 0; }

        /// Where the eye is `along` world units into `segment`, from nought to its length.
        Misc::WorldPosition at(std::size_t segment, double along) const;

    private:
        /// `from + c₁u + c₂u² + c₃u³`, for `u` from nought at the segment's first eye to one at its last.
        struct Segment
        {
            Misc::WorldPosition mFrom;
            std::array<osg::Vec3d, 3> mPowers;
            double mLength = 0.0;

            Misc::WorldPosition pointAt(double u) const;

            /// How fast the point moves with `u`: the length of the cubic's derivative.
            double speedAt(double u) const;

            /// The length from `u = 0` to `to`.
            double lengthTo(double to) const;
        };

        std::vector<PathPoint> mPoints;
        std::vector<Segment> mSegments;

        /// Per key, whether the eye stands still there: bytes, since a `std::vector<bool>` is no
        /// container.
        std::vector<char> mRests;
    };
}
