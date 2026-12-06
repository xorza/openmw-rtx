#pragma once

#include <osg/Vec3d>
#include <osg/Vec3f>

namespace Misc
{
    /// A place in the world: a point, in doubles, which a float cannot hold far from the world's origin, where
    /// it steps by a sixteenth of a unit a hundred cells out.
    ///
    /// **A point and not a vector**, as `std::chrono::time_point` stands beside `duration`: two places differ by
    /// an offset, a place moved by an offset is a place, and two places are not added nor a place scaled. An
    /// offset, a direction and an extent are `osg`'s vectors, in doubles or floats.
    ///
    /// **No conversion narrows it**: `osg::Vec3d` becomes an `osg::Vec3f` wherever one is asked for, which is how
    /// a place was narrowed on its way from the physics to a scene node with no line saying so. A place leaves
    /// by `fromOrigin`, for what composes with `osg`'s matrices, or by `narrowed`, where the floats are what is
    /// asked: a record of the file format's (`ESM::Position`), a cell's lookup. What is drawn takes it about a
    /// scene's origin (`Rtx::SceneOrigin::about`), the difference taken in doubles.
    class WorldPosition
    {
    public:
        /// The world's own origin.
        constexpr WorldPosition() = default;

        constexpr WorldPosition(const double x, const double y, const double z)
            : mX(x)
            , mY(y)
            , mZ(z)
        {
        }

        /// Where an offset from the world's origin leads: what `osg` and the file format hand as a position.
        explicit WorldPosition(const osg::Vec3d& fromOrigin)
            : mX(fromOrigin.x())
            , mY(fromOrigin.y())
            , mZ(fromOrigin.z())
        {
        }

        constexpr double x() const { return mX; }
        constexpr double y() const { return mY; }
        constexpr double z() const { return mZ; }

        /// The offset from the world's origin to here, whole.
        osg::Vec3d fromOrigin() const { return osg::Vec3d(mX, mY, mZ); }

        /// The floats nearest it: what a record holds, and never where a thing is drawn.
        osg::Vec3f narrowed() const
        {
            return osg::Vec3f(static_cast<float>(mX), static_cast<float>(mY), static_cast<float>(mZ));
        }

        WorldPosition& operator+=(const osg::Vec3d& by)
        {
            mX += by.x();
            mY += by.y();
            mZ += by.z();
            return *this;
        }

        WorldPosition& operator-=(const osg::Vec3d& by)
        {
            mX -= by.x();
            mY -= by.y();
            mZ -= by.z();
            return *this;
        }

        friend WorldPosition operator+(WorldPosition place, const osg::Vec3d& by) { return place += by; }

        friend WorldPosition operator-(WorldPosition place, const osg::Vec3d& by) { return place -= by; }

        /// How far `to` stands from `from`.
        friend osg::Vec3d operator-(const WorldPosition& to, const WorldPosition& from)
        {
            return osg::Vec3d(to.mX - from.mX, to.mY - from.mY, to.mZ - from.mZ);
        }

        constexpr bool operator==(const WorldPosition& other) const = default;

    private:
        double mX = 0.0;
        double mY = 0.0;
        double mZ = 0.0;
    };

    /// A place as text, every digit that tells it from its neighbours: what a failed comparison prints.
    template <class Stream>
        requires requires(Stream& stream, double number) {
            stream << number << ", ";
            stream.precision(17);
        }
    Stream& operator<<(Stream& stream, const WorldPosition& place)
    {
        const auto precision = stream.precision(17);
        stream << '(' << place.x() << ", " << place.y() << ", " << place.z() << ')';
        stream.precision(precision);
        return stream;
    }
}
