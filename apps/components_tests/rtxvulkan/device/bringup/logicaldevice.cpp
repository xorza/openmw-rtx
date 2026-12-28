#include <string>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/lossreporter.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>

namespace Rtx
{
    namespace
    {
        /// A logical device alone, with nothing made on it, as `Device`'s first part stands while the rest are made.
        struct RtxLogicalDeviceTest : Testing::DeviceTest
        {
            LogicalDevice mLogical{ *mHarness.mInstance, PhysicalDevice::select(mHarness.mInstance->getHandle(), {}),
                DeviceReport{} };
        };

        struct Words final : LossReporter
        {
            std::string describeLoss() const override { return "\nlost"; }
            std::string describeStall() const override { return "\nstalled"; }
        };

        /// **A loss is described by whoever stands for the device, and without anyone, as a device being made or taken
        /// apart**: before a reporter stands and after it went, the words are the logical device's own; between the two
        /// a loss and a stall each ask the reporter for its own.
        TEST_F(RtxLogicalDeviceTest, aLossIsDescribedByTheReporterThatStands)
        {
            const std::string alone = "\nthe device was being made or taken apart";
            EXPECT_EQ(mLogical.describeLoss(), alone);
            EXPECT_EQ(mLogical.describeStall(), alone);
            Testing::expectDies([&] { checkVk(mLogical, VK_ERROR_DEVICE_LOST, "vkTest"); },
                "vkTest failed: VK_ERROR_DEVICE_LOST \\(-4\\)\nthe device was being made or taken apart");
            {
                const Words words;
                const LogicalDevice::Reporting reporting(mLogical, words);
                EXPECT_EQ(mLogical.describeLoss(), "\nlost");
                EXPECT_EQ(mLogical.describeStall(), "\nstalled");
                Testing::expectDies([&] { checkVkWait(mLogical, VK_TIMEOUT, "a test", 1'000'000); },
                    "a test did not complete within 1 ms; the device has stopped answering\nstalled");
            }
            EXPECT_EQ(mLogical.describeLoss(), alone);
        }

        /// Any failure but a loss is the caller's to throw, and says nothing of the device.
        TEST_F(RtxLogicalDeviceTest, aFailureThatLostNothingIsThrownWithoutTheReport)
        {
            const Words words;
            const LogicalDevice::Reporting reporting(mLogical, words);
            try
            {
                checkVk(mLogical, VK_ERROR_OUT_OF_HOST_MEMORY, "vkTest");
                FAIL() << "a failure passed for a success";
            }
            catch (const DeviceError& raised)
            {
                EXPECT_EQ(std::string(raised.what()), "vkTest failed: VK_ERROR_OUT_OF_HOST_MEMORY (-1)");
            }
        }

        TEST_F(RtxLogicalDeviceTest, twoReportersOfOneDeviceAreAContractBroken)
        {
            const Words words;
            const LogicalDevice::Reporting reporting(mLogical, words);
            Testing::expectAssertDies(
                [&] { const LogicalDevice::Reporting second(mLogical, words); }, "two reporters of one device");
        }

        /// An entry point no driver has is a driver that advertises what it does not dispatch.
        TEST_F(RtxLogicalDeviceTest, anEntryPointTheDriverDoesNotDispatchIsUnsupported)
        {
            EXPECT_NE(mLogical.load<PFN_vkDeviceWaitIdle>("vkDeviceWaitIdle"), nullptr);
            EXPECT_THROW(mLogical.load<PFN_vkDeviceWaitIdle>("vkNobodyHasThisOMW"), Unsupported);
        }
    }
}
