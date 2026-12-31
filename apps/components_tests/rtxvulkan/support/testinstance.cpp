#include "testinstance.hpp"

#include <memory>
#include <span>
#include <string>

#include <components/common/language/result.hpp>
#include <components/rtx/base/error.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtxvulkan/device/bringup/instance.hpp>
#include <components/rtxvulkan/device/bringup/requirements.hpp>

namespace RtxVulkan::Testing {
Result<std::unique_ptr<Instance>, std::string> makeInstance(const Rtx::ValidationOptions& options) {
    if (Instance::getLoaderVersion() < sApiVersion) {
        return Err{ std::string("the Vulkan loader is absent or older than this renderer requires") };
    }

    try {
        return std::make_unique<Instance>(options, std::span<const char* const>{});
    } catch (const Rtx::Unsupported& obstacle) {
        return Err{ std::string("no Vulkan driver is installed: ") + obstacle.what() };
    }
}
} // namespace RtxVulkan::Testing
