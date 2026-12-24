#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <components/rtx/common/error.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>

namespace Rtx
{
    namespace
    {
        /// A teardown lets nothing out, whatever it was handed.
        ///
        /// **The one promise the idiom rests on.** Every destructor in this backend does work that fails when the
        /// device is lost, and an exception leaving one is `std::terminate`, which aborted the process on top of the
        /// fault description it had just built. So this asks about the kind of throw this tree does not make as well
        /// as the kind it does.
        TEST(RtxResultTest, aTearDownLetsNothingOutWhateverItWasHanded)
        {
            EXPECT_NO_THROW(tearDown("a teardown raised", [] { throw DeviceError("the device was lost"); }));
            // A plain value thrown on purpose.
            // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
            EXPECT_NO_THROW(tearDown("a teardown raised", [] { throw 7; }));

            bool ran = false;
            EXPECT_NO_THROW(tearDown("a teardown that could not raise", [&] { ran = true; }));
            EXPECT_TRUE(ran) << "the work never ran";
        }

        /// A driver whose list holds `length` and grows by one on each of the first `growths` fills.
        ///
        /// **The race `VK_INCOMPLETE` reports, made to happen.** Vulkan takes the count in one call and the elements
        /// in the next, so a driver may have more to say by the second; no real one does it on demand.
        auto aDriverWhoseListGrows(std::int32_t length, std::int32_t growths)
        {
            return [length, growths](std::uint32_t* count, std::int32_t* into) mutable {
                if (into == nullptr)
                {
                    *count = static_cast<std::uint32_t>(length);
                    return VK_SUCCESS;
                }

                const auto offered = static_cast<std::int32_t>(*count);
                if (growths > 0)
                {
                    --growths;
                    ++length;
                }

                const std::int32_t written = std::min(offered, length);
                for (std::int32_t at = 0; at < written; ++at)
                    into[at] = at;
                *count = static_cast<std::uint32_t>(written);

                return written < length ? VK_INCOMPLETE : VK_SUCCESS;
            };
        }

        /// A list that grew between the count and the fill is asked for again, whole.
        ///
        /// **The defect this exists for.** `vkGetPhysicalDeviceSurfaceFormatsKHR` offered one more format than a
        /// moment earlier, `checkVk` called `VK_INCOMPLETE` a failure, and the process ended during start-up with a
        /// swapchain half built.
        TEST(RtxResultTest, anEnumerationAsksAgainWhenTheDriverHadMoreToSay)
        {
            const std::vector<std::int32_t> once
                = enumerateVk<std::int32_t>("a driver that grew once", aDriverWhoseListGrows(3, 1));
            EXPECT_EQ(once, (std::vector<std::int32_t>{ 0, 1, 2, 3 })) << "the fourth is the one that arrived late";

            // Twice over, because one retry looks exactly like a loop that runs at most once.
            const std::vector<std::int32_t> twice
                = enumerateVk<std::int32_t>("a driver that grew twice", aDriverWhoseListGrows(3, 2));
            EXPECT_EQ(twice, (std::vector<std::int32_t>{ 0, 1, 2, 3, 4 }));

            // A driver with nothing to add is asked once and answers whole.
            EXPECT_EQ(enumerateVk<std::int32_t>("a settled driver", aDriverWhoseListGrows(3, 0)),
                (std::vector<std::int32_t>{ 0, 1, 2 }));
        }

        /// A list that shrank is trimmed to what the fill actually wrote.
        ///
        /// **The other half of the same race, and the silent one.** A fill that wrote fewer than offered answers
        /// `VK_SUCCESS`, so a caller keeping the count it asked with would hand back elements the driver never
        /// touched.
        TEST(RtxResultTest, anEnumerationKeepsOnlyWhatTheFillWrote)
        {
            const auto shrinking = [](std::uint32_t* count, std::int32_t* into) {
                if (into == nullptr)
                {
                    *count = 4;
                    return VK_SUCCESS;
                }

                into[0] = 11;
                into[1] = 22;
                *count = 2;
                return VK_SUCCESS;
            };

            EXPECT_EQ(
                enumerateVk<std::int32_t>("a driver that shrank", shrinking), (std::vector<std::int32_t>{ 11, 22 }));
        }

        /// An empty list comes back empty, and the fill is never asked for.
        TEST(RtxResultTest, anEnumerationOfNothingAsksForNothing)
        {
            bool filled = false;
            const auto empty = [&](std::uint32_t* count, const std::int32_t* into) {
                filled = filled || into != nullptr;
                *count = 0;
                return VK_SUCCESS;
            };

            EXPECT_TRUE(enumerateVk<std::int32_t>("a driver with an empty list", empty).empty());
            EXPECT_FALSE(filled) << "a fill into no elements reads as a second count query";
        }

        /// Every element carries the prototype before the driver reads it.
        ///
        /// **What a Vulkan structure needs and a handle does not.** `vkGetPipelineExecutableStatisticsKHR` reads each
        /// element's `sType` on the way in, so a value-initialised list is refused.
        TEST(RtxResultTest, anEnumerationStampsEveryElementBeforeTheDriverReadsIt)
        {
            bool stamped = false;
            const auto reads = [&](std::uint32_t* count, std::int32_t* into) {
                if (into == nullptr)
                {
                    *count = 2;
                    return VK_SUCCESS;
                }

                stamped = into[0] == 7 && into[1] == 7;
                into[0] = 1;
                into[1] = 2;
                return VK_SUCCESS;
            };

            EXPECT_EQ(enumerateVk<std::int32_t>("a driver that reads what it is handed", reads, 7),
                (std::vector<std::int32_t>{ 1, 2 }));
            EXPECT_TRUE(stamped) << "the driver was handed elements it had not stamped";
        }

        /// A list that never settles ends and names itself, rather than being asked forever.
        ///
        /// **A bound, for the reason `awaitVk` has one.** A driver that lengthens its answer on
        /// every ask cannot be told from one that is working, and a hang says nothing at all.
        TEST(RtxResultTest, anEnumerationThatNeverSettlesEndsAndNamesItself)
        {
            try
            {
                enumerateVk<std::int32_t>("a driver that never settles", aDriverWhoseListGrows(3, 1000));
                ADD_FAILURE() << "the enumeration returned, so a list that never settles looks like one that did";
            }
            catch (const DeviceError& e)
            {
                EXPECT_NE(std::string(e.what()).find("a driver that never settles"), std::string::npos) << e.what();
                EXPECT_NE(std::string(e.what()).find(std::to_string(sEnumerationTries)), std::string::npos) << e.what();
            }
        }

        /// **A lost device names what was in flight**: the submits after the last the host knew
        /// finished, by their timeline values, and every heap; none in flight says so.
        TEST(RtxResultTest, aLostDeviceNamesWhatWasInFlight)
        {
            MemoryReport memory;
            memory.mHeapCount = 1;
            memory.mHeaps[0] = HeapUse{ .mSize = 1ull << 30, .mReserved = 1ull << 20, .mLive = 1ull << 20 };
            const std::string heaps = describeMemory(memory);
            EXPECT_EQ(describeInFlight(1207, 1204, memory),
                "\nsubmits in flight: 3, 1205 to 1207 (1204 known finished)\nvideo memory:\n" + heaps);
            EXPECT_EQ(describeInFlight(12, 12, memory),
                "\nsubmits in flight: 0 (12 known finished)\nvideo memory:\n" + heaps);
        }
    }
}
