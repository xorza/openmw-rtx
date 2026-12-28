#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <volk.h>

#include "driverprofile.hpp"
#include "handled.hpp"
#include "physicaldevice.hpp"
#include "requirements.hpp"
#include "result.hpp"

namespace Rtx
{
    class Instance;
    class LossReporter;
    class ValidationLog;

    /// What a device is made to say of the work on it: every pipeline of itself
    /// (`PipelineReport`), and every zone of a frame what its counters read.
    struct DeviceReport
    {
        /// Where the driver's own code of each pipeline is written as text, a file a pipeline
        /// (`PipelineCodeFolder`), or empty for none: the instructions a profiler's view shows, for
        /// a device no profiler there reads. Asked for at creation, as the statistics are, and
        /// RADV then compiles every pipeline past its cache.
        std::filesystem::path mCodeFolder{};

        /// Whether the zones read the device's counters (`ZoneCounters`), where the
        /// driver offers them: `RunProfile::mZoneCounters`.
        bool mCounters = false;

        /// Whether the queue keeps the record of the zones it passed that costs the driver a copy of every command
        /// buffer, NVIDIA's checkpoints (`ValidationOptions::mBreadcrumbs`). The buffer markers, two writes a zone
        /// that cost nothing a bench can see, are on wherever a driver has them.
        bool mBreadcrumbs = false;

        /// The device extensions something besides the renderer needs of this device, asked once it is
        /// chosen and before it is made, since none can be enabled after: an upscaler's runtime. Each
        /// is enabled where the device offers it; null for none.
        std::function<std::vector<std::string>(VkInstance, VkPhysicalDevice, const DriverProfile&)> mAskedExtensions{};
    };

    /// Which `VkObjectType` a handle is, so `LogicalDevice::setName` takes the handle and never a type a caller
    /// could get wrong. Every handle this backend names is listed; one that is not is a compile error.
    /// The handles are distinct pointer types on the 64-bit targets this backend runs on, which is what
    /// lets them be told apart at all.
    template <class Handle>
    struct ObjectTypeOf;

    template <>
    struct ObjectTypeOf<VkBuffer>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_BUFFER;
    };

    template <>
    struct ObjectTypeOf<VkImage>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_IMAGE;
    };

    template <>
    struct ObjectTypeOf<VkImageView>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_IMAGE_VIEW;
    };

    template <>
    struct ObjectTypeOf<VkSampler>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_SAMPLER;
    };

    template <>
    struct ObjectTypeOf<VkPipeline>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_PIPELINE;
    };

    template <>
    struct ObjectTypeOf<VkSemaphore>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_SEMAPHORE;
    };

    template <>
    struct ObjectTypeOf<VkQueryPool>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_QUERY_POOL;
    };

    template <>
    struct ObjectTypeOf<VkAccelerationStructureKHR>
    {
        static constexpr VkObjectType value = VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR;
    };

    /// **The `VkDevice`, its one queue, and what was enabled on it.** It knows nothing made on it: what is takes this,
    /// and this outlives it, which the order `Device` declares its parts in holds.
    class LogicalDevice
    {
    public:
        /// Takes the swapchain where `instance` loaded a surface, which it does for a window and
        /// never headless, and each option (`getOptionalExtensions`) the device offers whole whose
        /// needs are met by what is taken by then.
        ///
        /// @param instance must outlive the device. Not held: a `VkDevice` does not reference its
        ///        instance, but every entry point reached through it does.
        LogicalDevice(const Instance& instance, PhysicalDevice&& physicalDevice, const DeviceReport& report);
        ~LogicalDevice() = default;

        /// Pinned: what is made on it holds it by reference, and an allocator its physical device's heaps.
        LogicalDevice(const LogicalDevice&) = delete;
        LogicalDevice& operator=(const LogicalDevice&) = delete;

        VkDevice getHandle() const { return mHandle.get(); }
        VkQueue getQueue() const { return mQueue; }
        std::uint32_t getQueueFamily() const { return mPhysicalDevice.getQueueFamily(); }
        const PhysicalDevice& getPhysicalDevice() const { return mPhysicalDevice; }

        /// The instance the device was made on, which NGX's Vulkan entry points ask for. Not owned:
        /// the instance outlives the device, as `Instance` says.
        VkInstance getInstanceHandle() const { return mInstance; }

        /// The instance's validation log, null where the layers are off: what a worker that calls on the device's
        /// behalf files its errors in (`AdoptedThread`).
        ValidationLog* getValidationLog() const { return mValidationLog; }

        /// Whether the device was made with `option`, whole.
        bool has(const DeviceOption option) const { return mTaken[static_cast<std::size_t>(option)]; }

        /// Whether `vkQueuePresentKHR` may be handed a fence it signals when the presentation
        /// engine has finished with an image — the only thing that says so, since a queue-idle
        /// proves the queue is empty and not that the compositor has let go. Under either name the extension has.
        bool hasPresentFences() const
        {
            return has(DeviceOption::PresentFences) || has(DeviceOption::PresentFencesExt);
        }

        /// Whether a present carries an id and a wait for it can be asked (`Swapchain::awaitLatency`).
        bool hasPresentWait() const { return has(DeviceOption::PresentIds) && has(DeviceOption::PresentWait); }

        /// The entry point `name` of an option the device has, which volk does not hold. Throws `Unsupported` where the
        /// driver advertises the extension and dispatches nothing.
        template <class Call>
        Call load(const char* const name) const
        {
            return reinterpret_cast<Call>(loadEntry(name));
        }

        /// Attaches a name to a Vulkan object so captures and validation messages name it. Compiled
        /// to nothing in release: an unreadable capture is a debugging session that does not
        /// happen, and a released build has no captures.
        template <class Handle>
        void setName([[maybe_unused]] Handle handle, [[maybe_unused]] std::string_view name) const
        {
            // Terminated here and nowhere else, so a release build constructs nothing at all — and a
            // caller may hand over a literal or a view into a path it is already holding.
            if constexpr (sDebugNames)
                setNameImpl(
                    ObjectTypeOf<Handle>::value, reinterpret_cast<std::uint64_t>(handle), std::string(name).c_str());
        }

        /// Whether `setName` reaches the driver, which is what says a name may be chained into a
        /// create info that has no object of its own to name.
        bool namesObjects() const { return sDebugNames && mSetObjectName != nullptr; }

        /// Whether every submit is logged and watched to its end, `ValidationOptions::mWatchSubmits`.
        bool watchesSubmits() const { return mWatchesSubmits; }

        /// Opens a named region in `commands`, so a capture or a profile shows what each stretch of
        /// the frame is. Kept in release, which is the build a profiler reads; `name` arrives
        /// terminated, so a label costs a call and no allocation.
        void beginLabel(VkCommandBuffer commands, const char* name) const
        {
            if (mBeginLabel != nullptr)
                beginLabelImpl(commands, name);
        }

        void endLabel(VkCommandBuffer commands) const
        {
            if (mEndLabel != nullptr)
                mEndLabel(commands);
        }

        /// What the reporter says of a lost device, and of a wait that ran out, for `checkVk` and `checkVkWait`. With
        /// none, that the device was being made or taken apart.
        std::string describeLoss() const;
        std::string describeStall() const;

        /// Who answers `describeLoss` and `describeStall`, for as long as this stands. One at a time, asserted.
        class [[nodiscard]] Reporting
        {
        public:
            Reporting(LogicalDevice& device, const LossReporter& reporter);
            ~Reporting();

            Reporting(const Reporting&) = delete;
            Reporting& operator=(const Reporting&) = delete;

        private:
            LogicalDevice& mDevice;
        };

    private:
        PFN_vkVoidFunction loadEntry(const char* name) const;

        void setNameImpl(VkObjectType type, std::uint64_t handle, const char* name) const;
        void beginLabelImpl(VkCommandBuffer commands, const char* name) const;

        PhysicalDevice mPhysicalDevice;

        /// The instance the device was made on, held as a handle because NGX asks for one and the
        /// device does not otherwise keep it (`Instance` outlives every device made on it).
        VkInstance mInstance = VK_NULL_HANDLE;
        ValidationLog* mValidationLog = nullptr;

        Root<VkDevice, vkDestroyDevice> mHandle;
        VkQueue mQueue = VK_NULL_HANDLE;

        /// Which options the device was made with, by `DeviceOption`.
        std::array<bool, sDeviceOptions> mTaken{};

        PFN_vkSetDebugUtilsObjectNameEXT mSetObjectName = nullptr;
        PFN_vkCmdBeginDebugUtilsLabelEXT mBeginLabel = nullptr;
        PFN_vkCmdEndDebugUtilsLabelEXT mEndLabel = nullptr;

        bool mWatchesSubmits = false;

        /// Atomic, because a failed call on a compiling thread reads it.
        std::atomic<const LossReporter*> mReporter = nullptr;
    };

    /// Throws `DeviceError` naming `call` and the result unless `result` is `VK_SUCCESS`, for a
    /// call on the device. `VK_ERROR_DEVICE_LOST` is `deviceFailed` with what the device says about
    /// the fault, which is the one moment that question may be asked. `VK_INCOMPLETE` is a failure
    /// here; `enumerateVk` is the one caller that answers it. One overload wherever a device
    /// stands, so no call that can lose it takes the path that cannot say so (`RtxSourceTreeTest`).
    ///
    /// **A `DeviceError` raised with a device standing ends that device's use.** Nothing catches one to go on
    /// with the device it came from: a start that raises ends in the error box, a run is abandoned, a teardown
    /// reports (`tearDown`). So a call that raises between two steps owes what it owns its release, which its
    /// members' destructors give, and owes nobody the state it stood in before: a batch whose blocks went back
    /// ahead of the wait that raised (`Batch::flush`), a block stood before its buffer was bound
    /// (`ContentArena::collect`), an acquire slot passed before its image was taken (`Presenter`) are read by
    /// nothing again. A caller that would go on after one owes those places the strong guarantee first.
    void checkVk(const LogicalDevice& device, VkResult result, const char* call);

    /// `checkVk` for a wait that was given `patience`: `VK_TIMEOUT` is `deviceFailed` under a
    /// message of its own, because it is the one that says nothing about what the device thought
    /// was wrong — only that it stopped saying anything at all. The buffer markers say where the
    /// queue stands (`FaultReport::describeMarkers`).
    void checkVkWait(const LogicalDevice& device, VkResult result, const char* what, std::uint64_t patience);

    /// Waits for `fence`, and ends the process through `deviceFailed` naming `what` if the device
    /// does not answer in time: with `UINT64_MAX` a stalled submit took the whole test suite with it.
    ///
    /// @param patience nanoseconds to allow; a parameter so a test can reach the failure.
    void awaitVk(const LogicalDevice& device, VkFence fence, const char* what, std::uint64_t patience = sPatience);

    /// A list of `device`'s, as `enumerateChecked` asks it.
    template <class T, class Enumerate>
    std::vector<T> enumerateVk(
        const LogicalDevice& device, const char* call, Enumerate&& enumerate, const T& prototype = T{})
    {
        return enumerateChecked([&](const VkResult result, const char* const named) { checkVk(device, result, named); },
            call, std::forward<Enumerate>(enumerate), prototype);
    }
}
