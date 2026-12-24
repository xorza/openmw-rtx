#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC and BPTC formats, which Windows's gl.h lacks
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/image.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/rtx/image/alphaimage.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>
#include <components/rtx/preprocess/texture/chainscratch.hpp>
#include <components/rtx/preprocess/texture/filefactspass.hpp>

namespace Rtx
{
    namespace
    {
        /// **A chain's making is admitted against what the system had left at the arbiter's last tick less what the
        /// makings admitted hold**: of 10 GiB left, two makings of six each pass alone, and the second beside the
        /// first does not; its ticket moved holds what it held, and both gone hold nothing. With no arbiter, or one
        /// that has not ticked, every making is admitted.
        TEST(RtxChainAdmissionTest, aMakingIsAdmittedAgainstWhatTheOthersHold)
        {
            constexpr std::uint64_t gib = std::uint64_t{ 1 } << 30;
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::MemoryArbiter memory(budget, Resource::SystemSampler::Sources{});
            ChainScratch scratch;
            scratch[ChainBuffer::Made] = static_cast<std::size_t>(6 * gib);
            const osg::ref_ptr<osg::Image> file = Testing::makeImage("painted.dds", 2, 2);

            ChainAdmission unbounded(nullptr);
            std::optional<ChainAdmission::Ticket> one = unbounded.admit(scratch, *file);
            std::optional<ChainAdmission::Ticket> two = unbounded.admit(scratch, *file);
            EXPECT_TRUE(one.has_value()) << "no figure, no bound";
            EXPECT_TRUE(two.has_value()) << "no figure, no bound";
            one.reset();
            two.reset();

            memory.take(Resource::SystemReading{ .mAvailable = 10 * gib, .mHeapFree = 0, .mAt = {} });
            ChainAdmission admission(&memory);
            std::optional<ChainAdmission::Ticket> first = admission.admit(scratch, *file);
            ASSERT_TRUE(first.has_value());
            EXPECT_EQ(admission.getHeld(), scratch.total());
            EXPECT_FALSE(admission.admit(scratch, *file).has_value()) << "two makings past what the system has left";

            ChainAdmission::Ticket moved = std::move(*first);
            first.reset();
            EXPECT_EQ(admission.getHeld(), scratch.total()) << "a ticket moved gave back what it held";
            moved = ChainAdmission::Ticket{};
            EXPECT_EQ(admission.getHeld(), 0u);
            EXPECT_TRUE(admission.admit(scratch, *file).has_value()) << "alone once the first went";
            EXPECT_EQ(admission.getHeld(), 0u) << "a ticket dropped at once";
        }
    }
}
