#include <cstddef>
#include <cstdint>

#include <gtest/gtest.h>

#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/rtx/scene/mesharrivals.hpp>

namespace Rtx
{
    namespace
    {
        /// Fills an arrival of `vertices` vertices, every position at `x`, its indices counting up.
        void arrive(MeshArrivals& arrivals, const MeshIndex mesh, const std::uint32_t vertices, const float x,
            const std::uint32_t indices = 3)
        {
            const MeshArrivals::Filling into
                = arrivals.add(mesh, MeshArrivals::Lengths{ .mVertices = vertices, .mIndices = indices });
            for (osg::Vec3f& position : into.mPositions)
                position = osg::Vec3f(x, 0.0f, 0.0f);
            for (std::uint32_t at = 0; at < indices; ++at)
                into.mIndices[at] = at;
        }

        /// **Each slot answers its last arrival's runs**: two meshes laid end to end read back their own, a slot that
        /// arrives again stands for its first, and one let go of answers nothing.
        TEST(RtxMeshArrivalsTest, eachSlotAnswersItsLastArrival)
        {
            MeshArrivals arrivals;
            arrive(arrivals, MeshIndex(0), 4, 1.0f);
            arrive(arrivals, MeshIndex(3), 3, 2.0f, 0);
            ASSERT_TRUE(arrivals.holds(MeshIndex(0)));
            ASSERT_TRUE(arrivals.holds(MeshIndex(3)));
            EXPECT_FALSE(arrivals.holds(MeshIndex(1))) << "a slot between two arrivals";
            EXPECT_FALSE(arrivals.holds(MeshIndex(4))) << "a slot past every arrival";

            const MeshGeometry first = arrivals.of(MeshIndex(0));
            EXPECT_EQ(first.mPositions.size(), 4u);
            EXPECT_EQ(first.mNormals.size(), 4u);
            EXPECT_EQ(first.mColours.size(), 4u);
            EXPECT_TRUE(first.mExtraTexCoords.empty());
            EXPECT_EQ(first.mPositions[3].x(), 1.0f);
            EXPECT_EQ(first.mIndices.size(), 3u);
            EXPECT_EQ(arrivals.of(MeshIndex(3)).mPositions[0].x(), 2.0f) << "the second arrival read the first's run";
            EXPECT_TRUE(arrivals.of(MeshIndex(3)).mIndices.empty()) << "an arrival that brought no indices";

            arrive(arrivals, MeshIndex(0), 5, 7.0f);
            EXPECT_EQ(arrivals.of(MeshIndex(0)).mPositions.size(), 5u);
            EXPECT_EQ(arrivals.of(MeshIndex(0)).mPositions[4].x(), 7.0f)
                << "a slot answered an arrival it stood again for";

            arrivals.forget(MeshIndex(3));
            EXPECT_FALSE(arrivals.holds(MeshIndex(3)));
            arrivals.forget(MeshIndex(3));
            arrivals.forget(MeshIndex(9));
            EXPECT_TRUE(arrivals.holds(MeshIndex(0))) << "forgetting one slot forgot another";

            // 4 + 5 + 3 vertices of 12 + 4 + 8 + 8 + 4 = 36 bytes, and 3 + 3 indices of 4: at least 456 bytes held.
            EXPECT_GE(arrivals.getBytes(), std::size_t{ 456 });
        }

        /// **A hand-over empties the arrivals and keeps their room**, so the next crossing of the same size allocates
        /// nothing; past the bound the room is cut back to it, as a world's first hand-over gives back hundreds of
        /// mebibytes, and each stream keeps its share. A vertex is 36 bytes over five streams, so 4,000 with no
        /// indices are 144,000 bytes, which a bound of 72,000 cuts to a half: 2,000 vertices' room, in which the next
        /// crossing of 2,000 allocates nothing.
        TEST(RtxMeshArrivalsTest, aClearKeepsTheRoomUpToItsBound)
        {
            MeshArrivals arrivals;
            arrive(arrivals, MeshIndex(0), 1000, 1.0f);
            arrive(arrivals, MeshIndex(1), 1000, 2.0f);
            const std::size_t held = arrivals.getBytes();

            arrivals.clear();
            EXPECT_FALSE(arrivals.holds(MeshIndex(0)));
            EXPECT_FALSE(arrivals.holds(MeshIndex(1)));
            EXPECT_EQ(arrivals.getBytes(), held) << "a clear under the bound gave the room back";

            EXPECT_EQ(Testing::allocationsIn([&] {
                arrive(arrivals, MeshIndex(1), 1000, 3.0f);
                arrive(arrivals, MeshIndex(0), 1000, 4.0f);
            }),
                0u)
                << "a second hand-over of the same size allocated";
            EXPECT_EQ(arrivals.of(MeshIndex(0)).mPositions[0].x(), 4.0f);

            arrivals.clear();
            MeshArrivals grown(72'000);
            arrive(grown, MeshIndex(2), 4000, 5.0f, 0);
            ASSERT_EQ(grown.getBytes(), std::size_t{ 144'000 });
            grown.clear();
            EXPECT_EQ(grown.getBytes(), std::size_t{ 72'000 }) << "a clear past the bound did not cut back to it";
            EXPECT_EQ(Testing::allocationsIn([&] { arrive(grown, MeshIndex(2), 2000, 6.0f, 0); }), 0u)
                << "a crossing inside the bound grew a stream";
            EXPECT_EQ(grown.of(MeshIndex(2)).mPositions[1999].x(), 6.0f);
        }
    }
}
