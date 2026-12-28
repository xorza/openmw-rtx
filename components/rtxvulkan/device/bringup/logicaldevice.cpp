#include "logicaldevice.hpp"

#include <algorithm>
#include <cassert>
#include <span>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtx/common/error.hpp>

#include "extensionfilter.hpp"
#include "instance.hpp"
#include "lossreporter.hpp"

namespace Rtx
{
    namespace
    {
        /// What a report says of a device nobody answers for.
        constexpr const char* sNoReporter = "\nthe device was being made or taken apart";
    }

    LogicalDevice::LogicalDevice(const Instance& instance, PhysicalDevice&& physicalDevice, const DeviceReport& report)
        : mPhysicalDevice(std::move(physicalDevice))
        , mInstance(instance.getHandle())
        , mValidationLog(instance.getValidationLog())
        , mWatchesSubmits(instance.watchesSubmits())
    {
        const Crash::NoteScope noted("making the device");

        // **What else needs the device is asked before it exists**, since an extension cannot be enabled
        // after `vkCreateDevice`. **Only what the device offers is enabled**: an extension the driver
        // lists but the card lacks makes `vkCreateDevice` fail. Asked of the device itself, as
        // `hasOptionalExtension` knows only the renderer's own optional list.
        std::vector<std::string> askedExtensions;
        if (report.mAskedExtensions != nullptr)
        {
            const std::span<const std::string> offered = mPhysicalDevice.getOfferedExtensions();
            const std::vector<std::string_view> offeredNames(offered.begin(), offered.end());
            askedExtensions = filterOfferedExtensions(
                report.mAskedExtensions(instance.getHandle(), mPhysicalDevice.getHandle(), mPhysicalDevice.getDriver()),
                offeredNames);
        }

        const std::span<const char* const> required = getRequiredDeviceExtensions();
        std::vector<const char*> extensions(required.begin(), required.end());
        for (const std::string& extension : askedExtensions)
            if (std::ranges::none_of(extensions, [&](const char* held) { return std::string_view(held) == extension; }))
                extensions.push_back(extension.c_str());

        // The swapchain rests on the surface, which the instance loads for a window and never
        // headless: one fact, stated where the instance was made, and read here rather than said
        // to the device a second time.
        if (instance.hasExtension(VK_KHR_SURFACE_EXTENSION_NAME))
        {
            extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
            if (std::ranges::any_of(mPhysicalDevice.getOfferedExtensions(),
                    [](const std::string& ext) { return ext == VK_EXT_HDR_METADATA_EXTENSION_NAME; }))
                extensions.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME);
        }

        // **An option is taken whole or not at all**: where the device offers every extension of it, has
        // the feature it is no use without, and every extension it needs is enabled. Its needs are settled before
        // its feature is asked, so that no two options taken chain one structure, and again after, so an option
        // offered without its feature enables nothing and takes down what rests on it. What a driver offers is not
        // what a device may enable: a present fence is offered to a device with no window, and rests on a
        // swapchain it has none of.
        for (const OptionalExtensions& option : getOptionalExtensions())
            mTaken[static_cast<std::size_t>(option.mOption)]
                = std::all_of(option.mExtensions.begin(), option.mExtensions.end(),
                    [&](const char* const name) { return mPhysicalDevice.hasOptionalExtension(name); });
        mTaken[static_cast<std::size_t>(DeviceOption::PerformanceQuery)] &= report.mCounters;
        mTaken[static_cast<std::size_t>(DeviceOption::Checkpoints)] &= report.mBreadcrumbs;
        const auto settle = [&] {
            settleOptions(getOptionalExtensions(), mTaken, [&](const char* const name) {
                return instance.hasExtension(name)
                    || std::any_of(extensions.begin(), extensions.end(),
                        [&](const char* const held) { return std::string_view(held) == name; });
            });
        };
        settle();

        // Only what is still taken is chained, into the query and into the creation alike.
        OptionalFeatures optional;
        VkBaseOutStructure* asked = nullptr;
        const auto chain = [&asked](VkBaseOutStructure& structure) {
            structure.pNext = asked;
            asked = &structure;
        };

        for (const OptionalExtensions& option : getOptionalExtensions())
            if (option.mFeature != nullptr && has(option.mOption))
                chain(option.mFeature->mStructure(optional));

        if (asked != nullptr)
        {
            VkPhysicalDeviceFeatures2 offered{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = asked, .features = {}
            };
            vkGetPhysicalDeviceFeatures2(mPhysicalDevice.getHandle(), &offered);

            // The vendor binary is not asked for: nothing here could read it, and a feature enabled
            // for nothing is a feature to explain.
            optional.mFault.deviceFaultVendorBinary = VK_FALSE;
        }

        for (const OptionalExtensions& option : getOptionalExtensions())
            if (option.mFeature != nullptr && has(option.mOption) && option.mFeature->mField(optional) != VK_TRUE)
                mTaken[static_cast<std::size_t>(option.mOption)] = false;
        settle();

        for (const OptionalExtensions& option : getOptionalExtensions())
            if (has(option.mOption))
                extensions.insert(extensions.end(), option.mExtensions.begin(), option.mExtensions.end());
        // What was taken, where `PhysicalDevice::describe` says what was offered.
        Log(Debug::Info) << "Device options taken: " << describeTaken(mTaken);

        DeviceFeatures features;
        requestRequiredFeatures(features);

        // The same chain again, of what was taken, in front of the features the renderer requires.
        asked = reinterpret_cast<VkBaseOutStructure*>(&features.mFeatures2);
        for (const OptionalExtensions& option : getOptionalExtensions())
            if (option.mFeature != nullptr && has(option.mOption))
                chain(option.mFeature->mStructure(optional));

        const float priority = 1.0f;
        const VkDeviceQueueCreateInfo queue{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .queueFamilyIndex = mPhysicalDevice.getQueueFamily(),
            .queueCount = 1,
            .pQueuePriorities = &priority,
        };

        const VkDeviceCreateInfo createInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = asked,
            .flags = 0,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue,
            .enabledLayerCount = 0,
            .ppEnabledLayerNames = nullptr,
            .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
            .ppEnabledExtensionNames = extensions.data(),
            // Superseded by the VkPhysicalDeviceFeatures2 in the chain, and the two cannot both be set.
            .pEnabledFeatures = nullptr,
        };

        VkDevice created = VK_NULL_HANDLE;
        checkVkWithoutDevice(
            vkCreateDevice(mPhysicalDevice.getHandle(), &createInfo, nullptr, &created), "vkCreateDevice");
        mHandle = Root<VkDevice, vkDestroyDevice>(created);

        // From here on a throw — a driver that advertises an extension it cannot dispatch, which
        // a load below reports — destroys the members already made, in reverse, and the device's
        // own handle last of all, which is what `Root` is for.
        vkGetDeviceQueue(mHandle.get(), mPhysicalDevice.getQueueFamily(), 0, &mQueue);

        // The required extensions' entry points are volk's, as every other call is, and asked of
        // the device once here, so a driver that advertises an extension it cannot dispatch fails
        // at start-up and not at its first structure.
        for (const char* const name : { "vkGetAccelerationStructureBuildSizesKHR", "vkCreateAccelerationStructureKHR",
                 "vkDestroyAccelerationStructureKHR", "vkCmdBuildAccelerationStructuresKHR",
                 "vkCmdWriteAccelerationStructuresPropertiesKHR", "vkCmdCopyAccelerationStructureKHR",
                 "vkGetAccelerationStructureDeviceAddressKHR", "vkCreateRayTracingPipelinesKHR",
                 "vkGetRayTracingShaderGroupHandlesKHR", "vkCmdTraceRaysKHR", "vkGetRayTracingShaderGroupStackSizeKHR",
                 "vkGetPipelineExecutablePropertiesKHR", "vkGetPipelineExecutableStatisticsKHR",
                 "vkGetPipelineExecutableInternalRepresentationsKHR" })
            loadEntry(name);

        if (instance.hasDebugUtils())
        {
            mSetObjectName = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
                vkGetDeviceProcAddr(mHandle.get(), "vkSetDebugUtilsObjectNameEXT"));
            mBeginLabel = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
                vkGetDeviceProcAddr(mHandle.get(), "vkCmdBeginDebugUtilsLabelEXT"));
            mEndLabel = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
                vkGetDeviceProcAddr(mHandle.get(), "vkCmdEndDebugUtilsLabelEXT"));
        }
    }

    PFN_vkVoidFunction LogicalDevice::loadEntry(const char* const name) const
    {
        const PFN_vkVoidFunction entry = vkGetDeviceProcAddr(mHandle.get(), name);
        if (entry == nullptr)
            throw Unsupported(
                std::string("the driver advertises the extension providing ") + name + " but does not dispatch it");
        return entry;
    }

    std::string LogicalDevice::describeLoss() const
    {
        const LossReporter* const reporter = mReporter;
        return reporter == nullptr ? sNoReporter : reporter->describeLoss();
    }

    std::string LogicalDevice::describeStall() const
    {
        const LossReporter* const reporter = mReporter;
        return reporter == nullptr ? sNoReporter : reporter->describeStall();
    }

    LogicalDevice::Reporting::Reporting(LogicalDevice& device, const LossReporter& reporter)
        : mDevice(device)
    {
        [[maybe_unused]] const LossReporter* const was = mDevice.mReporter.exchange(&reporter);
        assert(was == nullptr && "two reporters of one device");
    }

    LogicalDevice::Reporting::~Reporting()
    {
        mDevice.mReporter = nullptr;
    }

    void LogicalDevice::setNameImpl(VkObjectType type, std::uint64_t handle, const char* name) const
    {
        if (mSetObjectName == nullptr)
            return;

        const VkDebugUtilsObjectNameInfoEXT info{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
            .pNext = nullptr,
            .objectType = type,
            .objectHandle = handle,
            .pObjectName = name,
        };

        // Deliberately unchecked: a label on a debugging aid, called from every resource created; the only
        // documented failure is host memory exhaustion, which will announce itself elsewhere.
        mSetObjectName(mHandle.get(), &info);
    }

    void LogicalDevice::beginLabelImpl(VkCommandBuffer commands, const char* name) const
    {
        const VkDebugUtilsLabelEXT label{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
            .pNext = nullptr,
            .pLabelName = name,
            // Left black, which every tool reads as "no colour was chosen" and picks its own. A
            // palette here would be one this fork maintains against tools that already have one.
            .color = { 0.0f, 0.0f, 0.0f, 0.0f },
        };

        mBeginLabel(commands, &label);
    }

    void checkVk(const LogicalDevice& device, VkResult result, const char* call)
    {
        if (result == VK_SUCCESS)
            return;

        std::string message = describeFailure(result, call);
        if (result == VK_ERROR_DEVICE_LOST)
            deviceFailed(message + device.describeLoss());

        throw DeviceError(message);
    }

    void checkVkWait(const LogicalDevice& device, const VkResult result, const char* what, const std::uint64_t patience)
    {
        if (result == VK_TIMEOUT)
            deviceFailed(timedOut(what, patience) + device.describeStall());

        checkVk(device, result, what);
    }

    void awaitVk(const LogicalDevice& device, VkFence fence, const char* what, std::uint64_t patience)
    {
        checkVkWait(device, vkWaitForFences(device.getHandle(), 1, &fence, VK_TRUE, patience), what, patience);
    }
}
