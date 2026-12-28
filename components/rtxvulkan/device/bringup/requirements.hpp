#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/options/namedenum.hpp>

namespace Rtx
{
    /// Whether this build names its Vulkan objects, labels its command buffers and sets checkpoints:
    /// every build but Release. Read here, where what the build asks of the driver is decided, and
    /// asked by a caller before it builds a name, or a release run spends a heap allocation per
    /// texture on a name nothing can read.
    inline constexpr bool sDebugNames = OPENMW_RTX_DEBUG_NAMES;

    /// The Vulkan version the renderer is written against — a floor, not a negotiation, and push
    /// descriptors alone, core in 1.4, are worth it.
    inline constexpr std::uint32_t sApiVersion = VK_API_VERSION_1_4;

    /// A packed Vulkan version as `major.minor.patch`.
    std::string versionString(std::uint32_t version);

    /// Every feature structure the renderer touches, chained by the constructor. One type serves
    /// both directions — what a device offers and what the renderer asks for — so they cannot
    /// drift apart. Non-copyable because the `pNext` pointers refer to its own members.
    struct DeviceFeatures
    {
        /// Every structure chained: what a device whose extensions were checked is made with.
        DeviceFeatures();

        /// The core structures, and an extension's only where `offered` names it: what a candidate
        /// is asked, since a structure of an extension the device does not offer is no valid member
        /// of the chain, as `VK_EXT_pci_bus_info`'s is not (`PhysicalDevice::select`).
        explicit DeviceFeatures(std::span<const std::string> offered);

        DeviceFeatures(const DeviceFeatures&) = delete;
        DeviceFeatures& operator=(const DeviceFeatures&) = delete;
        ~DeviceFeatures() = default;

        VkPhysicalDeviceFeatures2 mFeatures2{};
        VkPhysicalDeviceVulkan12Features mVulkan12{};
        VkPhysicalDeviceVulkan13Features mVulkan13{};
        VkPhysicalDeviceVulkan14Features mVulkan14{};
        VkPhysicalDeviceAccelerationStructureFeaturesKHR mAccelerationStructure{};
        VkPhysicalDeviceRayQueryFeaturesKHR mRayQuery{};
        VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR mPositionFetch{};
        VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR mRayTracingMaintenance1{};

        /// What the fog's and the sprites' launches are made with (`TracePipeline`).
        VkPhysicalDeviceRayTracingPipelineFeaturesKHR mRayTracingPipeline{};

        /// What lets the driver be asked how it compiled a pipeline: registers a thread, spills,
        /// waves a multiprocessor. See `ComputePipeline`, which is where the answer is read.
        VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR mPipelineExecutable{};

        /// The device's real-time clock, read from a shader: what `StressPass` holds a queue
        /// against.
        VkPhysicalDeviceShaderClockFeaturesKHR mShaderClock{};

        /// What the pinned modules' `MaximallyReconvergesKHR` is gated on.
        VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR mMaximalReconvergence{};

    private:
        DeviceFeatures(std::span<const std::string> offered, bool every);
    };

    /// The properties worth reporting or budgeting against: one chained query, and the memory
    /// layout beside it. Non-copyable for the same reason as `DeviceFeatures`.
    struct DeviceProperties
    {
        /// Every structure chained, as `DeviceFeatures()` chains them.
        DeviceProperties();

        /// The core structures, and an extension's only where `offered` names it, as
        /// `DeviceFeatures(offered)` chains them.
        explicit DeviceProperties(std::span<const std::string> offered);

        DeviceProperties(const DeviceProperties&) = delete;
        DeviceProperties& operator=(const DeviceProperties&) = delete;
        ~DeviceProperties() = default;

        VkPhysicalDeviceProperties2 mProperties2{};
        VkPhysicalDeviceVulkan11Properties mVulkan11{};
        // Zeroed, as the API means its structures and flag sets to start.
        // NOLINTNEXTLINE(bugprone-invalid-enum-default-initialization)
        VkPhysicalDeviceVulkan12Properties mVulkan12{};

        /// The subgroup sizes a pipeline may ask for, and in which stages: what the trace's 32 lanes
        /// are held to (`SubgroupSize`).
        VkPhysicalDeviceVulkan13Properties mVulkan13{};
        VkPhysicalDeviceAccelerationStructurePropertiesKHR mAccelerationStructure{};

        /// The shader group handle's size and the two alignments a shader binding table is laid out
        /// against. `TracePipeline` is what reads them.
        VkPhysicalDeviceRayTracingPipelinePropertiesKHR mRayTracingPipeline{};

        /// The device's heaps and memory types, read once for the device that is chosen: the memory
        /// report names every heap in each report it makes (`MemoryAllocator::reportHeaps`).
        VkPhysicalDeviceMemoryProperties mMemory{};

        /// Where the device stands on the PCI bus, asked apart from the chain above and only of a
        /// device that lists `VK_EXT_pci_bus_info`: a property structure of an extension the device
        /// does not list is invalid usage in any chain.
        std::optional<VkPhysicalDevicePCIBusInfoPropertiesEXT> mPciBus;

    private:
        DeviceProperties(std::span<const std::string> offered, bool every);
    };

    /// A feature the renderer will not start without, and how to reach it in the chain, so one
    /// table both checks a device and asks for exactly the set that was checked.
    struct RequiredFeature
    {
        std::string_view mName;
        VkBool32& (*mField)(DeviceFeatures& features);
    };

    /// A format feature the renderer will not start without: the format, what it has to offer in
    /// optimal tiling, and what for. Vulkan makes most of what the frame writes mandatory and a
    /// few things optional, and a card that lacks an optional one is named for it here rather
    /// than found out by a validation message under the first texture.
    struct RequiredFormat
    {
        VkFormat mFormat;
        VkFormatFeatureFlags mFeatures;
        std::string_view mFor;
    };

    /// An image a texture is made as, which the device has to take: the format, what it is used
    /// for, how it is created, and what for. Asked once, when the device is chosen, both whether the
    /// device takes it and how large (`PhysicalDevice::Profile::mTextureSide`).
    struct RequiredImage
    {
        VkFormat mFormat;
        VkImageUsageFlags mUsage;
        VkImageCreateFlags mFlags;
        std::string mFor;
    };

    /// The extensions the renderer will not start without.
    std::span<const char* const> getRequiredDeviceExtensions();

    /// The table itself, in the order `PhysicalDevice::profileOf` reads the device's answers in.
    std::span<const RequiredFormat> getRequiredFormats();

    /// Every image a texture is made as: each format a file is uploaded in, its twin without the
    /// curve a chain is completed from, and the four-byte image a chain, a bake or a composite is
    /// written as, under the curve and off it. In the order `profileOf` reads the answers in.
    std::span<const RequiredImage> getRequiredTextureImages();

    /// What the renderer does where the driver offers it and goes without where it does not.
    enum class DeviceOption : std::uint8_t
    {
        FaultReport,
        MemoryBudget,
        MemoryPriority,
        PageableMemory,
        PresentFences,

        /// The same as the extensions spelled before their promotion, which a driver of before it
        /// offers alone: it yields to the promoted spelling, as DXVK takes either.
        PresentFencesExt,
        PresentIds,
        PresentWait,
        HdrMetadata,
        Checkpoints,
        BufferMarkers,
        UncachedMarkers,
        PerformanceQuery,
    };

    inline constexpr std::size_t sDeviceOptions = static_cast<std::size_t>(DeviceOption::PerformanceQuery) + 1;

    /// How an option is named in the log, which says once which a device took.
    inline constexpr NamedEnum sDeviceOptionNames{ std::array{
        std::pair{ DeviceOption::FaultReport, std::string_view("fault report") },
        std::pair{ DeviceOption::MemoryBudget, std::string_view("memory budget") },
        std::pair{ DeviceOption::MemoryPriority, std::string_view("memory priority") },
        std::pair{ DeviceOption::PageableMemory, std::string_view("pageable memory") },
        std::pair{ DeviceOption::PresentFences, std::string_view("present fences") },
        std::pair{ DeviceOption::PresentFencesExt, std::string_view("present fences (EXT)") },
        std::pair{ DeviceOption::PresentIds, std::string_view("present ids") },
        std::pair{ DeviceOption::PresentWait, std::string_view("present wait") },
        std::pair{ DeviceOption::HdrMetadata, std::string_view("HDR metadata") },
        std::pair{ DeviceOption::Checkpoints, std::string_view("checkpoints") },
        std::pair{ DeviceOption::BufferMarkers, std::string_view("buffer markers") },
        std::pair{ DeviceOption::UncachedMarkers, std::string_view("uncached markers") },
        std::pair{ DeviceOption::PerformanceQuery, std::string_view("performance query") },
    } };
    static_assert(sDeviceOptionNames.mNames.size() == sDeviceOptions, "every option named");

    /// The options `taken` holds, as the log says them: their names, a comma between, or "none".
    std::string describeTaken(std::span<const bool> taken);

    /// The features the options bring, each in its own structure: what a device that took an option
    /// is asked for, and enabled with where it has it. Outside `DeviceFeatures`, which is what the
    /// renderer requires, asked and enabled as one list: a feature it can do without has no place
    /// in a list a device is refused for lacking. Non-copyable for the reason `DeviceFeatures` is.
    struct OptionalFeatures
    {
        OptionalFeatures();
        OptionalFeatures(const OptionalFeatures&) = delete;
        OptionalFeatures& operator=(const OptionalFeatures&) = delete;
        ~OptionalFeatures() = default;

        VkPhysicalDeviceFaultFeaturesEXT mFault{};
        VkPhysicalDeviceMemoryPriorityFeaturesEXT mPriority{};
        VkPhysicalDevicePageableDeviceLocalMemoryFeaturesEXT mPageable{};
        VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR mPresentFences{};
        VkPhysicalDevicePresentIdFeaturesKHR mPresentIds{};
        VkPhysicalDevicePresentWaitFeaturesKHR mPresentWait{};
        VkPhysicalDeviceCoherentMemoryFeaturesAMD mCoherent{};
        VkPhysicalDevicePerformanceQueryFeaturesKHR mPerformanceQuery{};
    };

    /// The one feature an option is no use without, and how to reach its structure and its flag,
    /// so one table asks a device for it and enables it where the device has it.
    struct OptionalFeature
    {
        VkBaseOutStructure& (*mStructure)(OptionalFeatures& features);
        VkBool32& (*mField)(OptionalFeatures& features);
    };

    /// One option as extensions: the ones it is made of, enabled all or none, and what the registry
    /// says has to be enabled beside them — an instance extension or a device one — before any of
    /// them may be. An option whose needs are not met is not taken, however much of it the driver
    /// offers: a present fence rests on a swapchain, which a device with no window has none of.
    struct OptionalExtensions
    {
        DeviceOption mOption{};
        std::span<const char* const> mExtensions;
        std::span<const char* const> mNeeds;

        /// The feature the option is no use without, or nothing where its extensions are all it is.
        const OptionalFeature* mFeature = nullptr;

        /// The other spelling of this option, taken in its place where both could be: the two name one feature
        /// structure, and one chained twice is a cycle in `pNext`.
        std::optional<DeviceOption> mYieldsTo{};
    };

    /// The push constants Vulkan 1.4 guarantees a device, which every push block is held to at
    /// compile time (`pushRangeOf`) and a device that reports less is refused for.
    inline constexpr std::uint32_t sPushConstantsFloor = 256;

    /// The widest workgroup a kernel declares and the most shared memory one holds, each past what Vulkan 1.4
    /// guarantees a device (256 invocations and 16384 bytes): the sprites' scan and their shade run 1024 lanes a
    /// workgroup, and the shade keeps 28 bytes a lane beside them (`spriteshade.comp`). A device that reports
    /// less is refused for it, where it would fail at the kernel's pipeline. Held to every module the build
    /// ships (`RtxSpirvInterfaceTest`).
    inline constexpr std::uint32_t sWorkgroupLanesFloor = 1024;
    inline constexpr std::uint32_t sSharedMemoryFloor = 28672;

    /// Every option, in the order of `DeviceOption`. Reported by `openmw-rtxtool info`, so it is
    /// visible which a device offers; `LogicalDevice`'s constructor takes each it can, and says which
    /// (`LogicalDevice::has`).
    std::span<const OptionalExtensions> getOptionalExtensions();

    /// Takes out of `taken` every option a need of which is neither `given` nor an extension of an
    /// option still taken, until nothing more falls, whatever order the table lists them in, and only then every
    /// option whose other spelling still stands (`OptionalExtensions::mYieldsTo`): a spelling whose needs are not
    /// met takes nothing from the one whose are. `taken` is indexed as `options` is. Settled again after an option
    /// fell, what rested on it falls too, and one that yielded stays out.
    ///
    /// @param given whether an extension is enabled whatever the options are: the instance's, and
    ///        the device's required ones.
    template <class Given>
    void settleOptions(const std::span<const OptionalExtensions> options, const std::span<bool> taken, Given&& given)
    {
        const auto enabled = [&](const char* const name) {
            const auto named = [&](const char* const held) { return std::string_view(held) == name; };
            return given(name) || std::ranges::any_of(options, [&](const OptionalExtensions& other) {
                return taken[static_cast<std::size_t>(other.mOption)] && std::ranges::any_of(other.mExtensions, named);
            });
        };

        for (bool fell = true; fell;)
        {
            fell = false;
            for (const OptionalExtensions& option : options)
            {
                bool& held = taken[static_cast<std::size_t>(option.mOption)];
                if (held && !std::ranges::all_of(option.mNeeds, enabled))
                {
                    held = false;
                    fell = true;
                }
            }
        }

        for (const OptionalExtensions& option : options)
            if (option.mYieldsTo.has_value() && taken[static_cast<std::size_t>(*option.mYieldsTo)])
                taken[static_cast<std::size_t>(option.mOption)] = false;
    }

    /// The table itself, so a test can prove its entries address distinct fields.
    std::span<const RequiredFeature> getRequiredDeviceFeatures();

    /// Sets every required feature to `VK_TRUE`, leaving the rest alone.
    void requestRequiredFeatures(DeviceFeatures& features);

    /// Appends the name of each required feature `supported` lacks. Nothing is appended when the
    /// device qualifies. `supported` is mutable because the table's accessor serves both
    /// directions; nothing is written.
    void findMissingFeatures(DeviceFeatures& supported, std::vector<std::string_view>& missing);
}
