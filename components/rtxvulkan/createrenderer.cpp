#include "createrenderer.hpp"

#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtxvulkan/device/bringup/instance.hpp>

#include "vulkanrenderer.hpp"

namespace RtxVulkan {
std::unique_ptr<Rtx::Renderer> createVulkanRenderer(
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    const Rtx::RendererOptions& options
) {
    return std::make_unique<VulkanRenderer>(threads, disk, options);
}

SDL_WindowFlags vulkanWindowFlags() {
    // SDL makes such a window through the same loader and its drivers, and without them its
    // failure reads as any window's: a display that refused, which no host can tell from a
    // machine to skip.
    Instance::requireSurface();
    return SDL_WINDOW_VULKAN;
}
} // namespace RtxVulkan
