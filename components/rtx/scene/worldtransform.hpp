#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <glm/mat4x4.hpp>

#include <components/measures/worldposition.hpp>

namespace Rtx {
/// Object space to the world's, as what outlives a frame keeps it: the linear part in floats, which is all a row
/// takes of it, and where it stands in doubles. A row is this about the corner nearest it
/// (`InstanceRecord::mAbout`).
///
/// **Not a `glm::mat4`**, whose translation steps by a sixteenth of a unit a hundred cells out, where a head
/// hung on its bone stepped a pixel a frame (GitHub #98,
/// `.notes/research/2026-12-05-a-far-land-on-a-float-grid.md`). **Nor a `glm::dmat4`**, twice the bytes in every
/// row of the placement table and of the ring's cells.
class WorldTransform {
public:
    /// The identity.
    WorldTransform() = default;

    /// `world`'s linear part narrowed and its translation kept. Its last row is taken as an affine
    /// matrix's, as a row takes it.
    explicit WorldTransform(const glm::dmat4& world)
        : mTrans(glm::dvec3(world[3])) {
        for (std::int32_t axis = 0; axis < 3; ++axis) {
            for (std::int32_t along = 0; along < 3; ++along) {
                mLinear[at(axis, along)] = static_cast<float>(world[axis][along]);
            }
        }
    }

    /// The whole of it in doubles, for what composes or inverts it.
    glm::dmat4 toMatrix() const {
        return glm::dmat4(
            mLinear[0], mLinear[1], mLinear[2], 0.0, mLinear[3], mLinear[4], mLinear[5], 0.0, mLinear[6], mLinear[7],
            mLinear[8], 0.0, mTrans.x(), mTrans.y(), mTrans.z(), 1.0
        );
    }

    /// Where the object's axis `axis` points in the world, as long as a unit along it comes to there: the linear
    /// part's column.
    glm::vec3 linear(const std::int32_t axis) const {
        return glm::vec3(mLinear[at(axis, 0)], mLinear[at(axis, 1)], mLinear[at(axis, 2)]);
    }

    const Measures::WorldPosition& getTrans() const { return mTrans; }

    void setTrans(const Measures::WorldPosition& trans) { mTrans = trans; }

    bool operator==(const WorldTransform& other) const = default;

private:
    static std::size_t at(const std::int32_t axis, const std::int32_t along) {
        return static_cast<std::size_t>(axis) * 3 + static_cast<std::size_t>(along);
    }

    std::array<float, 9> mLinear{ 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

    /// The four bytes the doubles' alignment leaves, named and nought, so that every byte of a row is stated: a
    /// run's digest hashes a placement where it lies (`apps/rtxtool/instruments/scenedigest.cpp`).
    std::uint32_t mUnused = 0;

    Measures::WorldPosition mTrans;
};

static_assert(sizeof(WorldTransform) == 64, "a placement's transform outgrew the matrix of floats it replaced");
} // namespace Rtx
