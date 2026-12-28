#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <volk.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/files/conversion.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtx/common/shaderset.hpp>
#include <components/rtxvulkan/device/bringup/instance.hpp>
#include <components/rtxvulkan/device/bringup/loaderlayers.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/requirements.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/faultreport.hpp>
#include <components/rtxvulkan/device/diagnostics/notfinitecensus.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinecache.hpp>
#include <components/rtxvulkan/device/lifetime/graveyard.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/vulkanrenderer.hpp>

namespace Rtx
{
    namespace
    {
        /// Nothing of its own — a name, because `TEST_F` takes one identifier and prints it as the
        /// suite these tests are reported under.
        using RtxDeviceTest = Testing::DeviceTest;

        // An ending with nothing of its own takes no room beside its handle, under MSVC's ABI as under the others
        // (`OMW_NO_UNIQUE_ADDRESS`).
        static_assert(sizeof(Root<VkInstance, vkDestroyInstance>) == sizeof(VkInstance));

        /// **A wait for a value past every submit is a call out of its turn**, and not a device that
        /// stopped answering: nothing will signal it.
        TEST_F(RtxDeviceTest, aWaitForAValueNoSubmitSignalsIsAContractBroken)
        {
            const Device& device = *mHarness.mDevice;
            Testing::expectAssertDies(
                [&] { device.getPool().waitFor(device.getTimeline().getNext(), "a submit not made"); },
                "a wait for a value no submit signals");
        }

        /// A wait on a device that never answers ends the process as a crash, and says which wait it
        /// was.
        ///
        /// **The alternative cannot be told from success.** `vkWaitForFences` with no timeout makes a
        /// device that will never signal and one still working the same call, so every wait in this
        /// renderer has a deadline; this proves the deadline fires rather than being a number nobody has
        /// reached. A fence nothing submits against, and a patience short enough not to sit out the real
        /// one. **The report says where the queue stands**, from what a device still answering can be
        /// asked: the buffer markers both stages pass at a checkpoint once the queue is done with it,
        /// where the build marks and the driver offers them (`FaultReport::checkpoint`), and nothing anywhere
        /// else, NVIDIA's checkpoints being asked only of a lost device.
        TEST_F(RtxDeviceTest, aWaitOnADeviceThatNeverAnswersEndsAndNamesItself)
        {
            const Device& device = *mHarness.mDevice;
            const Checkpoint checkpoint{ "probe", 9 };
            getPool().submitAndWait(
                [&](VkCommandBuffer commands) { device.getFaults().checkpoint(commands, checkpoint); });
            const bool marks
                = device.getLogical().getPhysicalDevice().hasOptionalExtension(VK_AMD_BUFFER_MARKER_EXTENSION_NAME);

            const VkFenceCreateInfo unsignalled{
                .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .pNext = nullptr, .flags = 0
            };

            VkFence fence = VK_NULL_HANDLE;
            ASSERT_EQ(vkCreateFence(device.getLogical().getHandle(), &unsignalled, nullptr, &fence), VK_SUCCESS);

            // Named, because a count says a frame is stuck and nothing about which one. A crash,
            // because nothing goes on from a device that stopped answering, and the report is
            // taken where it was found.
            Testing::expectDies([&] { awaitVk(device.getLogical(), fence, "a submit nobody made", 1'000'000ull); },
                std::string("a submit nobody made did not complete within 1 ms; the device has stopped answering")
                    + (marks ? "\n  the top of the pipe last passed `probe` of frame 9"
                               "\n  the bottom of the pipe last passed `probe` of frame 9"
                             : "")
                    + "\nsubmits in flight: 0 \\(");

            // A picture's checkpoint names the picture, and not a frame.
            const Checkpoint picture{ "probe", sPictureCheckpoint | 4 };
            getPool().submitAndWait(
                [&](VkCommandBuffer commands) { device.getFaults().checkpoint(commands, picture); });
            if (marks)
                Testing::expectDies([&] { awaitVk(device.getLogical(), fence, "a submit nobody made", 1'000'000ull); },
                    "the top of the pipe last passed `probe` of picture 4");

            vkDestroyFence(device.getLogical().getHandle(), fence, nullptr);
        }

        /// **A create that fails adopts nothing.** Its output is undefined after a failure, and a
        /// driver may leave anything there: an owner that took it would end a handle that never
        /// was. A create that writes a sentinel and fails throws, and nothing waits to be ended.
        TEST_F(RtxDeviceTest, aCreateThatFailsAdoptsNothing)
        {
            const Device& device = *mHarness.mDevice;
            const auto failing
                = [](VkDevice, const VkSamplerCreateInfo*, const VkAllocationCallbacks*, VkSampler* out) {
                      *out = std::bit_cast<VkSampler>(std::uint64_t{ 0xdead });
                      return VK_ERROR_OUT_OF_HOST_MEMORY;
                  };
            const std::size_t held = device.getGraveyard().getHeldCount();

            using Deferred = Owned<VkSampler, vkDestroySampler>;
            EXPECT_THROW(
                Deferred::make(device.getGraveyard(), failing, VkSamplerCreateInfo{}, "a failed create"), DeviceError);
            EXPECT_EQ(device.getGraveyard().getHeldCount(), held) << "a failed create's output was buried";

            // Ended at once where it was adopted, which would destroy the sentinel here.
            using AtOnce = Immediate<VkSampler, vkDestroySampler>;
            EXPECT_THROW(
                AtOnce::make(device.getLogical().getHandle(), failing, VkSamplerCreateInfo{}, "a failed create"),
                DeviceError);
        }

        TEST_F(RtxDeviceTest, theValidationLayerIsLoaded)
        {
            // Without this every other test's clean bill of health means nothing.
            EXPECT_NE(mHarness.mInstance->getValidationLog(), nullptr);

            // And the loader says so: the one layer the tests are sure to load, from a library.
            const LoaderLayers& layers = mHarness.mInstance->getLayers();
            EXPECT_TRUE(layers.isHeard());
            EXPECT_TRUE(
                std::any_of(layers.getInserted().begin(), layers.getInserted().end(), [](const InsertedLayer& layer) {
                    return layer.mName == "VK_LAYER_KHRONOS_validation" && !layer.mLibrary.empty();
                }));
        }

        TEST_F(RtxDeviceTest, theDeviceHasAQueueAndEveryExtensionEntryPoint)
        {
            EXPECT_NE(mHarness.mDevice->getLogical().getHandle(), VK_NULL_HANDLE);
            EXPECT_NE(mHarness.mDevice->getLogical().getQueue(), VK_NULL_HANDLE);

            // Device construction throws when the device dispatches none of these, so reaching here
            // already proves it; asserting names the contract for anyone reading the failure. The
            // calls go through volk's pointers, which the device answered as well.
            for (const char* const name : { "vkCmdBuildAccelerationStructuresKHR",
                     "vkGetAccelerationStructureDeviceAddressKHR", "vkGetAccelerationStructureBuildSizesKHR" })
                EXPECT_NE(vkGetDeviceProcAddr(mHarness.mDevice->getLogical().getHandle(), name), nullptr) << name;
            EXPECT_NE(vkCmdBuildAccelerationStructuresKHR, nullptr);
            EXPECT_NE(vkGetAccelerationStructureDeviceAddressKHR, nullptr);
            EXPECT_NE(vkGetAccelerationStructureBuildSizesKHR, nullptr);

            // The one optional entry point, present exactly where the driver offers its extension.
            // An extension enabled and never read is what this proves gone.
            const PhysicalDevice& physical = mHarness.mDevice->getLogical().getPhysicalDevice();
            EXPECT_EQ(mHarness.mDevice->getFaults().canDescribeFault(),
                physical.hasOptionalExtension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME));

            // Which card it is, as the card watch opens it: the vendor the device states, and a PCI
            // address exactly where the driver lists `VK_EXT_pci_bus_info` — which AMD's Windows
            // driver does not for a low-end AMD integrated GPU, and the card watch then names none.
            const CardAddress address = physical.getAddress();
            EXPECT_EQ(address.mVendor, physical.getProperties().mProperties2.properties.vendorID);
            std::uint32_t count = 0;
            ASSERT_EQ(vkEnumerateDeviceExtensionProperties(physical.getHandle(), nullptr, &count, nullptr), VK_SUCCESS);
            std::vector<VkExtensionProperties> listed(count);
            ASSERT_EQ(
                vkEnumerateDeviceExtensionProperties(physical.getHandle(), nullptr, &count, listed.data()), VK_SUCCESS);
            const bool listsBus = std::any_of(listed.begin(), listed.end(), [](const VkExtensionProperties& extension) {
                return std::string_view(extension.extensionName) == VK_EXT_PCI_BUS_INFO_EXTENSION_NAME;
            });
            EXPECT_EQ(address.mPci.has_value(), listsBus);
        }

        /// The device and the renderer are made without a validation error. What the layers raise
        /// while either is made reaches no test's own drain, which takes whatever is on the log for
        /// a previous test's and drops it.
        TEST_F(RtxDeviceTest, theDeviceAndTheRendererAreMadeWithoutAValidationError)
        {
            for (const std::string& error : mHarness.mMadeWith)
                ADD_FAILURE() << "making the device: " << error;

            // Made before any test ran, by `DeviceEnvironment`.
            for (const std::string& error : Testing::getRendererMadeWith())
                ADD_FAILURE() << "making the renderer: " << error;
        }

        /// A device with no window takes no option that rests on a swapchain, whatever the driver
        /// offers: no present fence and no wait for a present. The test's device is made on an instance with no
        /// surface, as every headless run's is.
        TEST_F(RtxDeviceTest, aDeviceWithNoWindowTakesNoOptionThatRestsOnASwapchain)
        {
            ASSERT_FALSE(mHarness.mInstance->hasExtension(VK_KHR_SURFACE_EXTENSION_NAME));

            EXPECT_FALSE(mHarness.mDevice->getLogical().hasPresentFences());
            EXPECT_FALSE(mHarness.mDevice->getLogical().hasPresentWait());
        }

        /// **A module's census word is its place among the census set's modules, sorted by name**,
        /// whichever compile thread asked first, so a pipeline is the same to the driver's cache from run
        /// to run. `accumulate` sorts before `accumulateclamp`, `.` before `c`, and the `.spv` is no part
        /// of the name, here listed off the folder the set was read from. A module the set does not hold is
        /// refused by name.
        TEST_F(RtxDeviceTest, aModulesCensusWordIsItsPlaceInTheSortedSet)
        {
            const NotFiniteCensus* const census = getDevice().getCensus();
            ASSERT_NE(census, nullptr) << "the tests' device reads the census set";

            std::vector<std::string> modules;
            for (const std::filesystem::directory_entry& entry :
                std::filesystem::directory_iterator(std::filesystem::path(OPENMW_RTX_CENSUS_SHADER_DIR)))
                if (entry.path().extension() == ".spv")
                    modules.push_back(Files::pathToUnicodeString(entry.path().filename()));
            std::sort(modules.begin(), modules.end());
            ASSERT_FALSE(modules.empty());

            for (std::uint32_t at = 0; at < modules.size(); ++at)
                EXPECT_EQ(census->kernelOf(modules[at]), at) << modules[at];

            EXPECT_EQ(census->kernelOf("accumulate.comp.spv") + 1, census->kernelOf("accumulateclamp.comp.spv"));
            EXPECT_EQ(census->kernelOf("accumulate.comp"), census->kernelOf("accumulate.comp.spv"));
            EXPECT_THROW(census->kernelOf("nothing.comp.spv"), InputError);
        }

        /// **A set out of name order, or naming a module twice, is refused where the device is made**: `find`
        /// would miss a module the set holds, and the census would give two modules one word.
        TEST_F(RtxDeviceTest, aShaderSetOutOfNameOrderOrNamingAModuleTwiceIsRefused)
        {
            constexpr std::array<std::uint32_t, 1> words{ 0x07230203 };
            const std::array<std::array<ShaderModule, 2>, 2> refused{ {
                { { { "b.spv", words }, { "a.spv", words } } },
                { { { "a.spv", words }, { "a.spv", words } } },
            } };
            const Instance& instance = *mHarness.mInstance;
            for (const std::array<ShaderModule, 2>& modules : refused)
                Testing::expectDies(
                    [&] {
                        const Device device(instance, PhysicalDevice::select(instance.getHandle(), {}),
                            ShaderSet{ .mModules = modules }, PipelineCacheSpec{}, DeviceReport{});
                    },
                    "a shader set out of name order, or naming a module twice");
        }

        TEST_F(RtxDeviceTest, everyRequiredFeatureIsActuallySupported)
        {
            DeviceFeatures supported;
            vkGetPhysicalDeviceFeatures2(
                mHarness.mDevice->getLogical().getPhysicalDevice().getHandle(), &supported.mFeatures2);

            std::vector<std::string_view> missing;
            findMissingFeatures(supported, missing);

            EXPECT_TRUE(missing.empty()) << "first missing: " << (missing.empty() ? "" : missing.front());
        }

        TEST_F(RtxDeviceTest, theReportNamesTheDeviceAndItsRayTracingLimits)
        {
            const std::string report = mHarness.mDevice->getLogical().getPhysicalDevice().describe();

            EXPECT_NE(report.find(mHarness.mDevice->getLogical()
                              .getPhysicalDevice()
                              .getProperties()
                              .mProperties2.properties.deviceName),
                std::string::npos);
            EXPECT_NE(report.find("max primitive count"), std::string::npos);

            // The card and its driver on one line, which a record tells two machines apart by.
            const std::string card = Testing::getRenderer().describeCard();
            EXPECT_TRUE(card.starts_with(
                mHarness.mDevice->getLogical().getPhysicalDevice().getProperties().mProperties2.properties.deviceName))
                << card;
            EXPECT_EQ(card.find('\n'), std::string::npos) << card;

            // **The renderer's description holds it and ends with its own last line**, which the game's log writes
            // under a heading and `info` ends itself: a newline after it was a blank line in every log.
            const std::string description = Testing::getRenderer().describeDevice();
            EXPECT_NE(description.find(report), std::string::npos);
            EXPECT_TRUE(description.starts_with("loader:")) << description;
            EXPECT_TRUE(description.ends_with("logical device and every required entry point: ok")) << description;
        }
    }
}
