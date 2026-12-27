#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtxvulkan/createrenderer.hpp>
#include <components/rtxvulkan/device/bringup/instance.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/validation.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinecache.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>

namespace Rtx
{
    namespace
    {
        /// Nothing of its own — a name, because `TEST_F` takes one identifier and prints it as the
        /// suite this test is reported under.
        using RtxComputePipelineTest = Testing::DeviceTest;

        // The push range is the constants' type: its size, and nought for a pipeline pushed nothing,
        // whose layout then declares no range, since Vulkan takes no empty one.
        static_assert(pushRangeOf<NoConstants>(VK_SHADER_STAGE_COMPUTE_BIT).size == 0);
        static_assert(pushRangeOf<float>(VK_SHADER_STAGE_COMPUTE_BIT).size == sizeof(float));
        static_assert(pushRangeOf<float>(VK_SHADER_STAGE_COMPUTE_BIT).offset == 0);
        static_assert(pushRangeOf<float>(VK_SHADER_STAGE_RAYGEN_BIT_KHR).stageFlags == VK_SHADER_STAGE_RAYGEN_BIT_KHR);

        /// A pipeline whose shader cannot be opened leaves nothing behind, and its layout is its maker's to give
        /// back.
        ///
        /// The set layout and the pipeline layout are live by the time the module is looked for, in a layout the
        /// pass owns ahead of its pipelines, so a build that throws leaves them to the pass's unwind. What proves
        /// nothing outlived the device is the device closing with the layers watching and saying nothing: a live
        /// child is what `vkDestroyDevice` reports.
        ///
        /// A device of its own, closed inside the test, because the suite's is closed after the last test has run.
        /// **On the suite's instance, and with no pipeline cache**: a second instance loads the layers again for an
        /// answer this already has, and a cache is a quarter of a gigabyte read and written for a test whose one
        /// pipeline never compiles.
        TEST_F(RtxComputePipelineTest, aMissingShaderLeavesNothingBehindOnTheDevice)
        {
            const Instance& instance = *mHarness.mInstance;
            auto device = std::make_unique<Device>(instance, PhysicalDevice::select(instance.getHandle(), {}),
                shippedVulkanShaders(), PipelineCacheSpec{}, DeviceReport{});

            ValidationLog* log = instance.getValidationLog();
            ASSERT_NE(log, nullptr) << "the layers are what this test reads its answer from";

            constexpr std::array<VkDescriptorSetLayoutBinding, 1> bindings{ VkDescriptorSetLayoutBinding{
                0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr } };
            {
                // Pushed a float, so the layout holds a push range too.
                const PipelineLayout layout = computeLayout<float>(*device, bindings);
                EXPECT_THROW(ComputePipeline<float>(
                                 *device, { .mLayout = layout, .mModule = "no-such.comp.spv", .mName = "scratch" }),
                    InputError);
            }

            // What the failed build raised, taken away, so what is left to read is the teardown's.
            std::vector<std::string> raised;
            log->takeErrorsOnThisThread(raised);
            raised.clear();
            device.reset();

            log->takeErrorsOnThisThread(raised);
            for (const std::string& message : raised)
                ADD_FAILURE() << "validation error at device teardown: " << message;
        }

        /// **The writes take their types and counts from the table they are made against**, and
        /// hold the pass to it: a sampled image, a buffer and an array of two storage images come
        /// back as three writes of the table's types, counts 1, 1 and 2, into the set named. A binding
        /// left unwritten dies, and so does an array given one image of its two.
        TEST_F(RtxComputePipelineTest, descriptorWritesTakeTheTableTheyAreMadeAgainst)
        {
            constexpr std::array<VkDescriptorSetLayoutBinding, 3> bindings{ VkDescriptorSetLayoutBinding{ 0,
                                                                                VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1,
                                                                                VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
                VkDescriptorSetLayoutBinding{
                    1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
                VkDescriptorSetLayoutBinding{
                    2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2, VK_SHADER_STAGE_COMPUTE_BIT, nullptr } };
            const SetLayout layout = makeSetLayout(getDevice().getGraveyard(), bindings);

            // Never handed to Vulkan: a handle to compare against, not a set.
            const auto set = reinterpret_cast<VkDescriptorSet>(std::uintptr_t{ 0x5e7 });
            constexpr VkDescriptorImageInfo image{ VK_NULL_HANDLE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL };
            constexpr std::array<VkDescriptorImageInfo, 2> pair{ image, image };
            constexpr VkDescriptorBufferInfo block{ VK_NULL_HANDLE, 0, VK_WHOLE_SIZE };

            DescriptorWrites writes(layout, set);
            writes.image(0, image);
            writes.buffer(1, block);
            writes.images(2, pair);

            const std::span<const VkWriteDescriptorSet> written = writes.get();
            ASSERT_EQ(written.size(), bindings.size());
            for (std::size_t at = 0; at < bindings.size(); ++at)
            {
                SCOPED_TRACE(at);
                EXPECT_EQ(written[at].dstSet, set);
                EXPECT_EQ(written[at].dstBinding, bindings[at].binding);
                EXPECT_EQ(written[at].descriptorType, bindings[at].descriptorType);
                EXPECT_EQ(written[at].descriptorCount, bindings[at].descriptorCount);
            }
            EXPECT_TRUE(writes.against(layout.getBindings()));

            Testing::expectAssertDies(
                [&] {
                    DescriptorWrites partial(layout, set);
                    partial.image(0, image);
                    static_cast<void>(partial.get());
                },
                "a binding the table declares was left unwritten");
            Testing::expectAssertDies(
                [&] {
                    DescriptorWrites halfArray(layout, set);
                    halfArray.image(0, image);
                    halfArray.buffer(1, block);
                    halfArray.image(2, image);
                },
                "a binding written with another count than the table's");
        }
    }
}
