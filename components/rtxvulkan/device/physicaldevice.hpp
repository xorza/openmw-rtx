#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/common/cardaddress.hpp>

#include "driverprofile.hpp"
#include "requirements.hpp"

namespace Rtx
{
    /// One device the loader listed, as selection found it: what stops this renderer running on it,
    /// empty where nothing does, and what a log names it by.
    struct SurveyedDevice
    {
        std::string mName;

        /// Its kind, identifiers, Vulkan version, driver and video memory, as far as it answered.
        std::string mDetails;

        std::string mObstacle;
        bool mDiscrete = false;
    };

    /// The device selection takes of `devices`: the first discrete one nothing stops, else the first
    /// one nothing stops, or none.
    std::optional<std::size_t> chooseDevice(std::span<const SurveyedDevice> devices);

    /// One line a device of `devices`, saying whether it is `chosen`, passed over for it, or refused
    /// and why, with its details but for the chosen one's; no line break after the last, which a log and
    /// an error message each end as they do.
    std::string describeSurvey(std::span<const SurveyedDevice> devices, std::optional<std::size_t> chosen);

    /// A physical device that qualified, what it reported about itself, and what this renderer
    /// decided from that. `select` asks the device and `profileOf` decides, so a test can judge a
    /// card nobody here owns. A device that lacks a required extension or feature is rejected
    /// with that name in the message. There is no lesser path.
    class PhysicalDevice
    {
    public:
        /// What this renderer will do on a device, worked out once from what the device says of
        /// itself. Every question about the card is asked here and nowhere else, because this fork
        /// targets cards nobody here owns: `profileOf` is a function of the device's own answers, so
        /// a test hands it an RTX 2060's heaps and asks what the renderer would do.
        struct Profile
        {
            /// What stops this renderer running here, named, or empty where nothing does. Every other
            /// field means something only when this is empty.
            std::string mObstacle;

            /// The queue family that can do everything this renderer submits.
            std::uint32_t mQueueFamily = 0;

            /// Which of the options' extensions (`getOptionalExtensions`) this device offers, in the
            /// table's order: what it offers, and not what a device made on it takes, which the
            /// options' needs decide. The pointers are the static table's own, so they outlive
            /// every device.
            std::vector<const char*> mOptionalExtensions;

            /// How many bits of the device's clock the chosen queue writes into a timestamp, or nought
            /// where it writes none, so that queue reports nothing rather than something wrong.
            std::uint32_t mTimestampBits = 0;

            /// The largest side a texture may have: the least `maxExtent` over every image a texture
            /// is made as (`getRequiredTextureImages`), which is what `vkCreateImage` is valid
            /// against, and never more than `maxImageDimension2D`.
            std::uint32_t mTextureSide = 0;

            /// What differs by the device's vendor and driver.
            DriverProfile mDriver{};
        };

        /// Reads a device's own answers into the decisions this renderer makes from them. Nothing here
        /// calls Vulkan, so a test can hand it a card that is not plugged in. `supported` is mutable
        /// for the reason `findMissingFeatures` is; nothing writes to it.
        ///
        /// @param formats what the device offers for each of `getRequiredFormats`, in that order.
        /// @param images what the device takes of each of `getRequiredTextureImages`, in that order:
        ///        nothing for an image it does not take at all.
        /// @param presents for each of `queues`, whether it presents to the window; empty for a
        ///        renderer with no window, which needs neither a queue that presents nor a swapchain.
        static Profile profileOf(const DeviceProperties& properties, DeviceFeatures& supported,
            std::span<const std::string> extensions, std::span<const VkQueueFamilyProperties> queues,
            std::span<const VkFormatProperties> formats, std::span<const std::optional<VkImageFormatProperties>> images,
            std::span<const VkBool32> presents);

        /// Whether a queue family of a device presents to the window; empty for no window.
        using PresentQuery = std::function<bool(VkPhysicalDevice device, std::uint32_t family)>;

        /// Picks a device (`chooseDevice`) and logs every one the loader listed with what became of it
        /// (`describeSurvey`). Throws `Unsupported` listing every candidate and what each was missing
        /// when none qualifies — the one moment where a wall of text is the useful answer.
        static PhysicalDevice select(VkInstance instance, const PresentQuery& presents);

        VkPhysicalDevice getHandle() const { return mHandle; }

        const DeviceProperties& getProperties() const { return *mProperties; }

        /// Every extension the device lists, as it was asked once where the device was chosen.
        std::span<const std::string> getOfferedExtensions() const { return mOffered; }

        /// Whether the device's memory is the system's: an integrated device, as its type states.
        bool isUnified() const
        {
            return mProperties->mProperties2.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        }

        /// The queue family with graphics and compute, and that presents to the window where there
        /// is one.
        std::uint32_t getQueueFamily() const { return mProfile.mQueueFamily; }

        /// How many bits of the device's clock the chosen queue writes into a timestamp, or nought
        /// where it writes none — `Profile::mTimestampBits`, for the timer that reads the clock.
        std::uint32_t getTimestampBits() const { return mProfile.mTimestampBits; }

        /// The milliseconds `ticks` of the device's clock come to, at the queue's timestamp period:
        /// the one reading of a tick, so two counts compare as their milliseconds do. The product
        /// is exact for a period of whole nanoseconds, which every target's is, and the division
        /// rounds once, so a count that comes to an exact time of the nanosecond reads it.
        double timestampMs(std::uint64_t ticks) const;

        /// The largest side a texture may have — `Profile::mTextureSide`.
        std::uint32_t getTextureSide() const { return mProfile.mTextureSide; }

        /// What differs by the device's vendor and driver — `Profile::mDriver`.
        const DriverProfile& getDriver() const { return mProfile.mDriver; }

        /// What a build's scratch has to be aligned to, read once here for the two builders that
        /// lay scratch out.
        VkDeviceSize getStructureScratchAlignment() const
        {
            return mProperties->mAccelerationStructure.minAccelerationStructureScratchOffsetAlignment;
        }

        /// The device's vendor, and where it stands on the PCI bus where the driver says.
        CardAddress getAddress() const;

        /// Whether this device offers `name`, one of the options' extensions.
        bool hasOptionalExtension(const char* name) const;

        /// `Renderer::describeCard`: the name the driver gives the card, then the driver's own and its version.
        std::string describeCard() const;

        /// Multi-line report for `openmw-rtxtool info`.
        std::string describe() const;

    private:
        PhysicalDevice() = default;

        VkPhysicalDevice mHandle = VK_NULL_HANDLE;

        // By pointer so a move leaves the internal pNext chain pointing at the same memory.
        std::unique_ptr<DeviceProperties> mProperties;

        Profile mProfile;

        std::vector<std::string> mOffered;
    };
}
