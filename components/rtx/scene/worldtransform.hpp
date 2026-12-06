#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include <osg/Matrixd>

#include <components/misc/worldposition.hpp>

namespace Rtx
{
    /// Object space to the world's, as what outlives a frame keeps it: the linear part in floats, which is all a row
    /// takes of it, and where it stands in doubles. A row is this about the corner nearest it
    /// (`InstanceRecord::mAbout`).
    ///
    /// **Not an `osg::Matrixf`**, whose translation steps by a sixteenth of a unit a hundred cells out, where a head
    /// hung on its bone stepped a pixel a frame (GitHub #98,
    /// `docs/research/2026-12-05-a-far-land-on-a-float-grid.md`). **Nor an `osg::Matrixd`**, twice the bytes in every
    /// row of the placement table and of the ring's cells.
    class WorldTransform
    {
    public:
        /// The identity.
        WorldTransform() = default;

        /// `world`'s linear part narrowed and its translation kept. Its last column is taken as an affine
        /// matrix's, as a row takes it.
        explicit WorldTransform(const osg::Matrixd& world)
            : mTrans(Misc::WorldPosition(world.getTrans()))
        {
            for (std::int32_t row = 0; row < 3; ++row)
                for (std::int32_t column = 0; column < 3; ++column)
                    mLinear[at(row, column)] = static_cast<float>(world(row, column));
        }

        /// The whole of it in doubles, for what composes or inverts it.
        osg::Matrixd toMatrix() const
        {
            return osg::Matrixd(mLinear[0], mLinear[1], mLinear[2], 0.0, mLinear[3], mLinear[4], mLinear[5], 0.0,
                mLinear[6], mLinear[7], mLinear[8], 0.0, mTrans.x(), mTrans.y(), mTrans.z(), 1.0);
        }

        /// Row `row`, column `column` of the linear part, as `osg::Matrixf::operator()` indexes it.
        float linear(const std::int32_t row, const std::int32_t column) const { return mLinear[at(row, column)]; }

        const Misc::WorldPosition& getTrans() const { return mTrans; }

        void setTrans(const Misc::WorldPosition& trans) { mTrans = trans; }

        bool operator==(const WorldTransform& other) const = default;

    private:
        static std::size_t at(const std::int32_t row, const std::int32_t column)
        {
            return static_cast<std::size_t>(row) * 3 + static_cast<std::size_t>(column);
        }

        std::array<float, 9> mLinear{ 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f };

        /// The four bytes the doubles' alignment leaves, named and nought, so that every byte of a row is stated: a
        /// run's digest hashes a placement where it lies (`apps/rtxtool/instruments/scenedigest.cpp`).
        std::uint32_t mUnused = 0;

        Misc::WorldPosition mTrans;
    };

    static_assert(sizeof(WorldTransform) == 64, "a placement's transform outgrew the matrix of floats it replaced");
}
