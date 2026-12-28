#include <cstdint>
#include <thread>

#include <gtest/gtest.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/heldsubmit.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/graveyard.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

namespace Rtx
{
    namespace
    {
        using RtxGraveyardTest = Testing::DeviceTest;

        /// **A burial off the frame's thread is held until the submit it is stamped for has run**, a handle in the
        /// graveyard and the memory it is bound to in the allocator, which go back at one wait: a staging buffer let go
        /// of on another thread while a submit is held on the queue is one more of each, stamped for the submit after
        /// that one: neither a collect then nor the held submit's end ends them, and the wait on the submit after it
        /// does.
        TEST_F(RtxGraveyardTest, aBurialOffTheFramesThreadIsHeldUntilItsSubmitHasRun)
        {
            const Device& device = getDevice();
            Graveyard& graveyard = device.getGraveyard();
            MemoryAllocator& memory = device.getMemory();
            // Emptied first, of what the shard's tests before this one buried, which a wait here would end besides.
            device.getPool().waitIdle();
            device.getPool().collectIdle();
            ASSERT_EQ(graveyard.getHeldCount(), 0u);
            ASSERT_EQ(memory.getBuriedCount(), 0u);

            Testing::HeldSubmit held(device);
            const LentCommands commands = getPool().lend(1);
            const std::uint64_t submitted = held.submit(getPool().begin(commands[0]));

            std::jthread([&] {
                Buffer buried
                    = Buffer::staging(device.getMakers(), 64 * 1024, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "buried");
            }).join();
            EXPECT_EQ(graveyard.getHeldCount(), 1u);
            EXPECT_EQ(memory.getBuriedCount(), 1u);
            graveyard.collect();
            memory.collect();
            EXPECT_EQ(graveyard.getHeldCount(), 1u) << "the submit it is stamped for has not run";
            EXPECT_EQ(memory.getBuriedCount(), 1u) << "the submit it is stamped for has not run";

            held.release();
            device.getPool().waitFor(submitted, "test");
            EXPECT_EQ(graveyard.getHeldCount(), 1u) << "stamped for the submit after the one held";
            EXPECT_EQ(memory.getBuriedCount(), 1u) << "stamped for the submit after the one held";

            Testing::HeldSubmit next(device);
            const LentCommands more = getPool().lend(1);
            const std::uint64_t after = next.submit(getPool().begin(more[0]));
            next.release();
            device.getPool().waitFor(after, "test");
            EXPECT_EQ(graveyard.getHeldCount(), 0u) << "ended once every submit it could ride has run";
            EXPECT_EQ(memory.getBuriedCount(), 0u) << "ended once every submit it could ride has run";
        }
    }
}
