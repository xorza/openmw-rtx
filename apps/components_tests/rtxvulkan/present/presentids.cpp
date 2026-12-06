#include <cstdint>
#include <optional>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <components/rtxvulkan/present/presentids.hpp>

namespace Rtx
{
    namespace
    {
        /// **A frame waits for the present before the last the queue took, and for each once.** Nothing until the
        /// queue took two; then 1 after 2, and 2 after 3, each answered once however often it is asked. An id the
        /// queue refused is spent and never waited for: 4 is passed and refused, 5 is taken, and the present before
        /// the last taken is 3. Two presents with no frame asking between them leave the earlier unwaited: after 6
        /// and 7 the frame waits for 6, and 5 was waited for by none. A new handle's ids start again at 1.
        TEST(RtxPresentIdsTest, aFrameWaitsOnceForThePresentBeforeTheLastTheQueueTook)
        {
            using Awaited = std::optional<std::uint64_t>;
            PresentIds ids;
            const auto present = [&] {
                const std::uint64_t id = ids.pass();
                ids.queued();
                return id;
            };

            EXPECT_EQ(ids.takeAwaited(), Awaited()) << "no present was made";
            EXPECT_EQ(present(), 1u);
            EXPECT_EQ(ids.takeAwaited(), Awaited()) << "the first present has none before it";

            EXPECT_EQ(present(), 2u);
            EXPECT_EQ(ids.takeAwaited(), Awaited(1));
            EXPECT_EQ(ids.takeAwaited(), Awaited()) << "a present was waited for twice";

            EXPECT_EQ(present(), 3u);
            EXPECT_EQ(ids.takeAwaited(), Awaited(2));
            EXPECT_EQ(ids.takeAwaited(), Awaited()) << "a present was waited for twice";

            EXPECT_EQ(ids.pass(), 4u) << "an id the queue refuses is spent";
            EXPECT_EQ(ids.takeAwaited(), Awaited()) << "a present the queue refused moved the wait";
            EXPECT_EQ(present(), 5u);
            EXPECT_EQ(ids.takeAwaited(), Awaited(3)) << "the present before the last the queue took";

            EXPECT_EQ(present(), 6u);
            EXPECT_EQ(present(), 7u);
            EXPECT_EQ(ids.takeAwaited(), Awaited(6));
            EXPECT_EQ(ids.takeAwaited(), Awaited());

            EXPECT_EQ(PresentIds().pass(), 1u);
        }

        /// **The queue takes a present once, and one that passed an id**: queued with none passed, the wait would
        /// name id nought, which no present carries; queued twice, the frame would wait for the present it has only
        /// now made.
        TEST(RtxPresentIdsDeathTest, aPresentIsQueuedOnceAndAfterItsId)
        {
            Testing::expectAssertDies([] { PresentIds().queued(); }, "a present queued that passed no id");
            Testing::expectAssertDies(
                [] {
                    PresentIds ids;
                    ids.pass();
                    ids.queued();
                    ids.queued();
                },
                "one present queued twice");
        }
    }
}
