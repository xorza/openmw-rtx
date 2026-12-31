#pragma once

#include <glm/vec3.hpp>

namespace Measures {
/// A place in the world: a point, in doubles, which a float cannot hold far from the world's origin, where
/// it steps by a sixteenth of a unit a hundred cells out.
///
/// **A point and not a vector**, as `std::chrono::time_point` stands beside `duration`: two places differ by
/// an offset, a place moved by an offset is a place, and two places are not added nor a place scaled. An
/// offset, a direction and an extent are glm's vectors, in doubles or floats.
///
/// **No conversion narrows it**: a vector of doubles becomes one of floats wherever one is asked for, which is how a
/// place was narrowed on its way from the physics to a scene node with no line saying so. A place leaves by
/// `fromOrigin`, for what composes with matrices, or by `narrowed`, where the floats are what is asked: a record of
/// the file format's (`ESM::Position`), a cell's lookup. What is drawn takes it about a scene's origin
/// (`Rtx::SceneOrigin::about`), the difference taken in doubles.
class WorldPosition {
public:
    /// The world's own origin.
    constexpr WorldPosition() = default;

    constexpr WorldPosition(const double x, const double y, const double z)
        : mFromOrigin(x, y, z) {}

    /// Where an offset from the world's origin leads: what the graph and the file format hand as a position.
    constexpr explicit WorldPosition(const glm::dvec3& fromOrigin)
        : mFromOrigin(fromOrigin) {}

    constexpr double x() const { return mFromOrigin.x; }

    constexpr double y() const { return mFromOrigin.y; }

    constexpr double z() const { return mFromOrigin.z; }

    /// The offset from the world's origin to here, whole.
    constexpr const glm::dvec3& fromOrigin() const { return mFromOrigin; }

    /// The floats nearest it: what a record holds, and never where a thing is drawn.
    constexpr glm::vec3 narrowed() const { return glm::vec3(mFromOrigin); }

    constexpr WorldPosition& operator+=(const glm::dvec3& by) {
        mFromOrigin += by;
        return *this;
    }

    constexpr WorldPosition& operator-=(const glm::dvec3& by) {
        mFromOrigin -= by;
        return *this;
    }

    friend constexpr WorldPosition operator+(WorldPosition place, const glm::dvec3& by) { return place += by; }

    friend constexpr WorldPosition operator-(WorldPosition place, const glm::dvec3& by) { return place -= by; }

    /// How far `to` stands from `from`.
    friend constexpr glm::dvec3 operator-(const WorldPosition& to, const WorldPosition& from) {
        return to.mFromOrigin - from.mFromOrigin;
    }

    constexpr bool operator==(const WorldPosition& other) const = default;

private:
    glm::dvec3 mFromOrigin{ 0.0 };
};

/// A place as text, every digit that tells it from its neighbours: what a failed comparison prints.
template <class Stream>
    requires requires(Stream& stream, double number) {
        stream << number << ", ";
        stream.precision(17);
    }
Stream& operator<<(Stream& stream, const WorldPosition& place) {
    const auto precision = stream.precision(17);
    stream << '(' << place.x() << ", " << place.y() << ", " << place.z() << ')';
    stream.precision(precision);
    return stream;
}
} // namespace Measures
