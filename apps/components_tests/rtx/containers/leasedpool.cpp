#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <stdexcept>
#include <tuple>

#include <gtest/gtest.h>

#include <components/rtx/containers/leasedpool.hpp>

namespace Rtx
{
    namespace
    {
        /// What a test's pool lends: which one it is, by the order made.
        struct Worker
        {
            std::uint32_t mNumber = 0;
        };

        /// A pool and how many workers it made.
        struct Counted
        {
            explicit Counted(const std::size_t most)
                : mPool(most)
            {
            }

            LeasedPool<Worker>::Lease take()
            {
                return mPool.take([&] { return std::make_unique<Worker>(Worker{ .mNumber = mMade++ }); });
            }

            LeasedPool<Worker> mPool;
            std::uint32_t mMade = 0;
        };

        /// **A worker given back is the next one lent, and one made only where none is free**: two leases at once
        /// are two workers, and once both went the next two leases are those two again, the last given back first.
        TEST(RtxLeasedPoolTest, aWorkerGivenBackIsLentAgainAndOneMadeOnlyWhereNoneIsFree)
        {
            Counted counted(2);
            {
                const LeasedPool<Worker>::Lease first = counted.take();
                const LeasedPool<Worker>::Lease second = counted.take();
                EXPECT_EQ(first->mNumber, 0u);
                EXPECT_EQ((*second).mNumber, 1u);
            }
            const LeasedPool<Worker>::Lease again = counted.take();
            const LeasedPool<Worker>::Lease other = counted.take();
            EXPECT_EQ(again->mNumber, 0u) << "the one given back last";
            EXPECT_EQ(other->mNumber, 1u);
            EXPECT_EQ(counted.mMade, 2u);
        }

        /// **A lease gives its place back however it ends**: work that throws while it holds the pool's one worker,
        /// and a worker that throws as it is made, each leave the place free, three times over in a pool of one,
        /// where a place a throw left counted made every caller after as many throws wait for ever. The worker a
        /// throw unwound past is not lent again, its work left half way: the next lease makes another.
        TEST(RtxLeasedPoolTest, aLeaseGivesItsPlaceBackHoweverItEnds)
        {
            Counted counted(1);
            for (std::uint32_t at = 0; at < 3; ++at)
            {
                EXPECT_THROW(
                    {
                        const LeasedPool<Worker>::Lease held = counted.take();
                        EXPECT_EQ(held->mNumber, at) << "a worker a throw unwound past, lent again";
                        throw std::runtime_error("the work failed");
                    },
                    std::runtime_error);
            }
            EXPECT_EQ(counted.mMade, 3u);

            LeasedPool<Worker> unmade(1);
            for (std::uint32_t at = 0; at < 3; ++at)
            {
                EXPECT_THROW(std::ignore = unmade.take([]() -> std::unique_ptr<Worker> {
                    throw std::runtime_error("no worker could be made");
                }),
                    std::runtime_error);
            }
            EXPECT_EQ(unmade.take([] { return std::make_unique<Worker>(Worker{ .mNumber = 7 }); })->mNumber, 7u);
        }

        /// **A caller past the pool's workers waits for one to come back**: a second thread asks a pool of one while
        /// the first lease stands, and takes the one worker once it is given back, none made for it.
        TEST(RtxLeasedPoolTest, aCallerPastThePoolsWorkersTakesOneGivenBack)
        {
            Counted counted(1);
            std::promise<void> asking;
            std::future<std::uint32_t> taken;
            {
                const LeasedPool<Worker>::Lease held = counted.take();
                taken = std::async(std::launch::async, [&] {
                    asking.set_value();
                    return counted.take()->mNumber;
                });
                asking.get_future().wait();
            }
            EXPECT_EQ(taken.get(), 0u);
            EXPECT_EQ(counted.mMade, 1u);
        }
    }
}
