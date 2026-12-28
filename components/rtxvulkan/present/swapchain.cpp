#include "swapchain.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#undef NOGDI
#include <dxgi1_6.h>
#include <windows.h>
#include <wrl/client.h>
#pragma comment(lib, "dxgi.lib")
#endif
#include <volk.h>

#include <components/crashcatcher/crash.hpp>
#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>
#include <components/rtxvulkan/device/device.hpp>

#include "presentfence.hpp"
#include "surface.hpp"

namespace Rtx
{
    namespace
    {
        /// How long a wait on the presentation engine stands before the frame goes on without it:
        /// an image to acquire, or a present to land. A tenth of a second, six refreshes at sixty,
        /// and not the lost device's `sPatience`: an engine that withholds images from a window it
        /// shows is normal (`Acquired::NotYet`), and ten seconds a frame would be a frozen game.
        constexpr std::uint64_t sPresentPatienceNs = 100'000'000;

        bool hasNoExtent(const VkExtent2D extent)
        {
            return extent.width == 0 || extent.height == 0;
        }

        /// What the surface will accept, in the order the caller would rather have. FIFO is the
        /// only mode a surface must support, so it ends every list here and nothing below has to
        /// answer for a driver that offers little else.
        VkPresentModeKHR chooseFrom(
            const std::span<const VkPresentModeKHR> modes, std::initializer_list<VkPresentModeKHR> wanted)
        {
            for (const VkPresentModeKHR mode : wanted)
                if (std::find(modes.begin(), modes.end(), mode) != modes.end())
                    return mode;

            return VK_PRESENT_MODE_FIFO_KHR;
        }

        /// A surface format as the log says it: the two this renderer asks for by name, and any
        /// other by its numbers.
        std::string describeFormat(const VkSurfaceFormatKHR format)
        {
            const std::string space = format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR ? std::string("sRGB")
                : format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT ? std::string("HDR10 Rec.2020 PQ")
                : format.colorSpace == VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT
                ? std::string("scRGB linear HDR")
                : "colour space " + std::to_string(static_cast<std::int32_t>(format.colorSpace));
            switch (format.format)
            {
                case VK_FORMAT_A2B10G10R10_UNORM_PACK32:
                    return "A2B10G10R10_UNORM_PACK32 in " + space;
                case VK_FORMAT_R16G16B16A16_SFLOAT:
                    return "R16G16B16A16_SFLOAT in " + space;
                case VK_FORMAT_B8G8R8A8_UNORM:
                    return "B8G8R8A8_UNORM in " + space;
                case VK_FORMAT_R8G8B8A8_UNORM:
                    return "R8G8B8A8_UNORM in " + space;
                default:
                    return "format " + std::to_string(static_cast<std::int32_t>(format.format)) + " in " + space;
            }
        }

        std::string_view nameOf(VkPresentModeKHR mode)
        {
            switch (mode)
            {
                case VK_PRESENT_MODE_MAILBOX_KHR:
                    return "mailbox";
                case VK_PRESENT_MODE_IMMEDIATE_KHR:
                    return "immediate";
                case VK_PRESENT_MODE_FIFO_RELAXED_KHR:
                    return "fifo relaxed";
                default:
                    return "fifo";
            }
        }
    }

    float querySdrWhiteLevelNits(const LUID adapterLuid, const UINT32 sourceId)
    {
#ifdef _WIN32
        DISPLAYCONFIG_SDR_WHITE_LEVEL whiteLevel{};
        whiteLevel.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL;
        whiteLevel.header.size = sizeof(whiteLevel);
        whiteLevel.header.adapterId = adapterLuid;
        whiteLevel.header.id = sourceId;

        if (DisplayConfigGetDeviceInfo(&whiteLevel.header) == ERROR_SUCCESS && whiteLevel.SDRWhiteLevel > 0)
        {
            const float nits = (static_cast<float>(whiteLevel.SDRWhiteLevel) / 1000.0f) * 80.0f;
            return std::clamp(nits, 80.0f, 400.0f);
        }
#else
        (void)adapterLuid;
        (void)sourceId;
#endif
        return 203.0f;
    }

    HdrCapabilities queryWindowsHdr()
    {
        HdrCapabilities result{};
#ifdef _WIN32
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
            return result;

        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
        for (UINT a = 0; factory->EnumAdapters1(a, &adapter) != DXGI_ERROR_NOT_FOUND; ++a)
        {
            Microsoft::WRL::ComPtr<IDXGIOutput> output;
            for (UINT o = 0; adapter->EnumOutputs(o, &output) != DXGI_ERROR_NOT_FOUND; ++o)
            {
                Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
                if (SUCCEEDED(output.As(&output6)))
                {
                    DXGI_OUTPUT_DESC1 desc{};
                    if (SUCCEEDED(output6->GetDesc1(&desc))
                        && desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
                    {
                        result.mSupported = true;
                        result.mPeakNits = desc.MaxLuminance >= 300.0f ? desc.MaxLuminance : 1000.0f;

                        UINT32 pathCount = 0;
                        UINT32 modeCount = 0;
                        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) == ERROR_SUCCESS)
                        {
                            std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
                            std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
                            if (QueryDisplayConfig(
                                    QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr)
                                == ERROR_SUCCESS)
                            {
                                for (UINT32 i = 0; i < pathCount; ++i)
                                {
                                    DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName{};
                                    sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                                    sourceName.header.size = sizeof(sourceName);
                                    sourceName.header.adapterId = paths[i].sourceInfo.adapterId;
                                    sourceName.header.id = paths[i].sourceInfo.id;
                                    if (DisplayConfigGetDeviceInfo(&sourceName.header) == ERROR_SUCCESS
                                        && std::wstring_view(sourceName.viewGdiDeviceName) == desc.DeviceName)
                                    {
                                        result.mPaperWhiteNits = querySdrWhiteLevelNits(
                                            paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id);
                                        break;
                                    }
                                }
                            }
                        }
                        return result;
                    }
                }
            }
        }
#endif
        return result;
    }

    VkSurfaceFormatKHR chooseSurfaceFormat(const std::span<const VkSurfaceFormatKHR> formats, const bool hdrSupported)
    {
        if (formats.empty())
            throw Unsupported("the surface offers no formats");

        if (hdrSupported)
        {
            for (const VkSurfaceFormatKHR& format : formats)
                if (format.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32
                    && format.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT)
                    return format;
        }

        for (const VkSurfaceFormatKHR& format : formats)
            if ((format.format == VK_FORMAT_B8G8R8A8_UNORM || format.format == VK_FORMAT_R8G8B8A8_UNORM)
                && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return format;

        Log(Debug::Warning) << "This surface offers no preferred format, using the first available.";
        return formats.front();
    }

    VkSurfaceFormatKHR chooseSurfaceFormat(const std::span<const VkSurfaceFormatKHR> formats)
    {
        return chooseSurfaceFormat(formats, queryWindowsHdr().mSupported);
    }

    VkPresentModeKHR presentModeFor(const std::span<const VkPresentModeKHR> modes, const VerticalSync mode)
    {
        switch (mode)
        {
            case VerticalSync::Off:
                return chooseFrom(modes, { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR });
            case VerticalSync::Adaptive:
                return chooseFrom(modes, { VK_PRESENT_MODE_FIFO_RELAXED_KHR });
            case VerticalSync::On:
                break;
        }

        return VK_PRESENT_MODE_FIFO_KHR;
    }

    Swapchain::Swapchain(
        const Device& device, const Surface& surface, VkExtent2D extent, const VerticalSync verticalSync)
        : mDevice(device)
        , mSurface(surface)
        , mVerticalSync(verticalSync)
    {
        const VkPhysicalDevice physical = device.getLogical().getPhysicalDevice().getHandle();
        const std::optional<bool> presents = surface.supports(physical, device.getLogical().getQueueFamily());
        Crash::contract(presents.value_or(true),
            "a device chosen for a queue that does not present to its window (`PhysicalDevice::select`)");

        if (!presents.has_value() || !choose() || !create(extent, "the first"))
            throw DeviceError("the window's surface was lost as its first swapchain was made");
    }

    bool Swapchain::create(VkExtent2D extent, const std::string_view why)
    {
        const Crash::NoteScope noted("making the swapchain at {}x{}", extent.width, extent.height);
        const std::optional<VkSurfaceCapabilitiesKHR> asked
            = mSurface.getCapabilities(mDevice.getLogical().getPhysicalDevice().getHandle());
        if (!asked.has_value())
            return false;
        const VkSurfaceCapabilitiesKHR& capabilities = *asked;

        // A compositor that has already decided the size says so here; otherwise the window's size
        // is the request, clamped to what the surface will accept.
        if (capabilities.currentExtent.width != UINT32_MAX)
            mExtent = capabilities.currentExtent;
        else
            mExtent = VkExtent2D{
                std::clamp(extent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width),
                std::clamp(extent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height),
            };

        if (hasNoExtent(mExtent))
        {
            mExtent = VkExtent2D{};
            return true;
        }

        std::uint32_t images = capabilities.minImageCount + 1;
        if (capabilities.maxImageCount > 0)
            images = std::min(images, capabilities.maxImageCount);

        // What the surface will take, asked rather than assumed. The frame reaches the screen
        // as a blit, so a surface that will not be a transfer destination cannot be presented to at
        // all — and this renderer has no second way of filling one.
        if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0)
            throw Unsupported("this surface will not take a transfer, and the frame reaches it as a blit");

        // Opaque, and refused rather than substituted: the other modes blend a frame whose alpha
        // this renderer never set against whatever stands behind the window.
        if ((capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) == 0)
            throw Unsupported("this surface offers no opaque composite alpha, and the frame carries no alpha to blend");

        const VkSwapchainCreateInfoKHR create{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .pNext = nullptr,
            .flags = 0,
            .surface = mSurface.getHandle(),
            .minImageCount = images,
            .imageFormat = mFormat.format,
            .imageColorSpace = mFormat.colorSpace,
            .imageExtent = mExtent,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
            .preTransform = capabilities.currentTransform,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = mPresentMode,
            .clipped = VK_TRUE,
            .oldSwapchain = VK_NULL_HANDLE,
        };
        VkSwapchainKHR made = VK_NULL_HANDLE;
        const VkResult result = vkCreateSwapchainKHR(mDevice.getLogical().getHandle(), &create, nullptr, &made);
        if (result == VK_ERROR_SURFACE_LOST_KHR)
            return false;
        // A session with no desktop is the cause, not the format the driver names: an AMD driver answers
        // `VK_ERROR_FORMAT_NOT_SUPPORTED` there, for any format and any size.
        if (result != VK_SUCCESS && !Platform::Process::showsADesktop())
            throw Unsupported(
                std::format("vkCreateSwapchainKHR answered {}: this process's session shows no "
                            "desktop to present to, as a service's does, an SSH server's among "
                            "them; start it in the signed-in user's session",
                    resultName(result)));
        checkVk(mDevice.getLogical(), result, "vkCreateSwapchainKHR");
        mHandle = Immediate<VkSwapchainKHR, vkDestroySwapchainKHR>(mDevice.getLogical().getHandle(), made);
        mIds = PresentIds();

        mImages = enumerateVk<VkImage>(
            mDevice.getLogical(), "vkGetSwapchainImagesKHR", [&](std::uint32_t* count, VkImage* into) {
                return vkGetSwapchainImagesKHR(mDevice.getLogical().getHandle(), mHandle.get(), count, into);
            });

        if (mFormat.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT && vkSetHdrMetadataEXT != nullptr)
        {
            const VkSwapchainKHR swapchainHandle = mHandle.get();
            const VkHdrMetadataEXT metadata{
                .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
                .pNext = nullptr,
                .displayPrimaryRed = { 0.708f, 0.292f },
                .displayPrimaryGreen = { 0.170f, 0.797f },
                .displayPrimaryBlue = { 0.131f, 0.046f },
                .whitePoint = { 0.3127f, 0.3290f },
                .maxLuminance = mHdr.mPeakNits,
                .minLuminance = 0.0001f,
                .maxContentLightLevel = mHdr.mPeakNits,
                .maxFrameAverageLightLevel = mHdr.mPaperWhiteNits,
            };
            vkSetHdrMetadataEXT(mDevice.getLogical().getHandle(), 1, &swapchainHandle, &metadata);
        }

        // **A line a swapchain**, so a log that ends in a present names the one it was made on.
        Log(Debug::Info) << std::format("Swapchain, {}: {}x{}, {} images, {}, {}, present fences {}, present wait {}",
            why, mExtent.width, mExtent.height, mImages.size(), describeFormat(mFormat), nameOf(mPresentMode),
            mDevice.getLogical().hasPresentFences() ? "on" : "off",
            mDevice.getLogical().hasPresentWait() ? "on" : "off");
        if (isHdr())
            Log(Debug::Info) << std::format("Swapchain HDR metadata: paper white {:.0f} nits, peak {:.0f} nits",
                mHdr.mPaperWhiteNits, mHdr.mPeakNits);
        return true;
    }

    bool Swapchain::choose()
    {
        const VkPhysicalDevice physical = mDevice.getLogical().getPhysicalDevice().getHandle();
        const std::optional<std::vector<VkSurfaceFormatKHR>> formats = mSurface.getFormats(physical);
        std::optional<std::vector<VkPresentModeKHR>> modes = mSurface.getPresentModes(physical);
        if (!formats.has_value() || !modes.has_value())
            return false;
        mHdr = queryWindowsHdr();
        mFormat = chooseSurfaceFormat(*formats, mHdr.mSupported);
        mPresentModes = std::move(*modes);
        mPresentMode = presentModeFor(mPresentModes, mVerticalSync);
        return true;
    }

    void Swapchain::release()
    {
        mHandle.reset();
        mImages.clear();
        mIds = PresentIds();
    }

    bool Swapchain::recreate(VkExtent2D extent)
    {
        release();
        return create(extent, "made again");
    }

    bool Swapchain::renew(VkExtent2D extent)
    {
        assert(!isMade() && "a swapchain renewed before the old one was let go");
        return choose() && create(extent, "on a surface made again");
    }

    bool Swapchain::setVerticalSync(VerticalSync mode)
    {
        if (mode == mVerticalSync)
            return false;

        mVerticalSync = mode;

        // What the surface offers decides, so two settings can mean one mode. A driver with no
        // relaxed FIFO answers `Adaptive` with plain FIFO, and rebuilding the swapchain to arrive at
        // the mode it already had is a stall for nothing.
        const VkPresentModeKHR wanted = presentModeFor(mPresentModes, mVerticalSync);
        if (wanted == mPresentMode)
            return false;

        mPresentMode = wanted;
        Log(Debug::Info) << "Swapchain: presenting " << nameOf(mPresentMode);

        return true;
    }

    Acquired Swapchain::acquire(VkSemaphore ready, std::uint32_t& index)
    {
        assert(isMade() && "an image asked of a swapchain a hidden surface left unmade");

        // Bounded, and the bound is no image this frame rather than a failure: a compositor that
        // stops handing images back is indistinguishable from one that is merely slow, and both
        // `VK_TIMEOUT` and `VK_NOT_READY` are success codes of an acquire.
        const VkResult result = vkAcquireNextImageKHR(
            mDevice.getLogical().getHandle(), mHandle.get(), sPresentPatienceNs, ready, VK_NULL_HANDLE, &index);

        switch (result)
        {
            case VK_SUCCESS:
            // Suboptimal still produces a usable image; taking it and rebuilding after the present
            // keeps the semaphore that was just signalled from being left dangling.
            case VK_SUBOPTIMAL_KHR:
                return Acquired::Image;
            case VK_ERROR_OUT_OF_DATE_KHR:
                return Acquired::Stale;
            case VK_TIMEOUT:
            case VK_NOT_READY:
                return Acquired::NotYet;
            case VK_ERROR_SURFACE_LOST_KHR:
                return Acquired::Lost;
            default:
                checkVk(mDevice.getLogical(), result, "vkAcquireNextImageKHR");
                return Acquired::Image;
        }
    }

    Presented Swapchain::present(VkSemaphore finished, std::uint32_t index, PresentFence* presented)
    {
        const VkFence fence = presented != nullptr ? presented->arm(mDevice) : VK_NULL_HANDLE;
        const VkSwapchainPresentFenceInfoKHR signalled{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR,
            .pNext = nullptr,
            .swapchainCount = 1,
            .pFences = &fence,
        };

        const std::uint64_t id = mIds.pass();
        const VkPresentIdKHR identified{
            .sType = VK_STRUCTURE_TYPE_PRESENT_ID_KHR,
            .pNext = presented != nullptr ? &signalled : nullptr,
            .swapchainCount = 1,
            .pPresentIds = &id,
        };

        const VkSwapchainKHR presenting = mHandle.get();
        const VkPresentInfoKHR present{
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .pNext = mDevice.getLogical().hasPresentWait() ? static_cast<const void*>(&identified) : identified.pNext,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &finished,
            .swapchainCount = 1,
            .pSwapchains = &presenting,
            .pImageIndices = &index,
            .pResults = nullptr,
        };

        const VkResult result = vkQueuePresentKHR(mDevice.getLogical().getQueue(), &present);
        if (presented != nullptr)
            presented->answered(result);
        if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
            mIds.queued();
        if (result == VK_SUBOPTIMAL_KHR)
            return Presented::Suboptimal;
        if (result == VK_ERROR_OUT_OF_DATE_KHR)
            return Presented::Stale;
        if (result == VK_ERROR_SURFACE_LOST_KHR)
            return Presented::Lost;

        checkVk(mDevice.getLogical(), result, "vkQueuePresentKHR");
        return Presented::Shown;
    }

    void Swapchain::awaitLatency()
    {
        const bool refreshed
            = mPresentMode == VK_PRESENT_MODE_FIFO_KHR || mPresentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
        if (!mDevice.getLogical().hasPresentWait() || !refreshed || !isMade())
            return;

        const std::optional<std::uint64_t> awaited = mIds.takeAwaited();
        if (!awaited.has_value())
            return;

        // A swapchain the surface outgrew or lost is the next present's to report, which the
        // presenter rebuilds from; a wait that ran out lets the frame go on.
        const VkResult result
            = vkWaitForPresentKHR(mDevice.getLogical().getHandle(), mHandle.get(), *awaited, sPresentPatienceNs);
        if (result == VK_SUCCESS || result == VK_TIMEOUT || result == VK_SUBOPTIMAL_KHR
            || result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_ERROR_SURFACE_LOST_KHR)
            return;
        checkVk(mDevice.getLogical(), result, "vkWaitForPresentKHR");
    }

    SurfaceState Swapchain::getSurfaceState() const
    {
        const std::optional<VkSurfaceCapabilitiesKHR> capabilities
            = mSurface.getCapabilities(mDevice.getLogical().getPhysicalDevice().getHandle());
        if (!capabilities.has_value())
            return SurfaceState::Lost;
        return hasNoExtent(capabilities->currentExtent) ? SurfaceState::Hidden : SurfaceState::Shown;
    }
}
