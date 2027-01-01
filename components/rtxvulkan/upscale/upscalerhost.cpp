#include "upscalerhost.hpp"

#include <cassert>
#include <string>
#include <vector>

#include <components/dlss/dlss.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtxvulkan/device/bringup/driverprofile.hpp>

namespace RtxVulkan {
UpscalerHost::UpscalerHost(
    Disk::FileSystem& disk,
    const Upscaling::UpscalerChoice choice,
    const Rtx::HostFolders& folders
)
    : mDisk(disk)
    , mChoice(choice)
    , mFolders(DlssLibrary::foldersIn(folders.mUserLocalData, folders.mGame)) {
    if (choice == Upscaling::UpscalerChoice::Dlss) {
        mDlss.emplace(mDisk, mFolders);
    }
}

std::vector<std::string> UpscalerHost::instanceExtensions() const {
    return mDlss.has_value() ? mDlss->requiredInstanceExtensions() : std::vector<std::string>();
}

std::vector<std::string> UpscalerHost::deviceExtensions(
    const VkInstance instance,
    const VkPhysicalDevice device,
    const DriverProfile& driver
) const {
    return mDlss.has_value() ? mDlss->requiredDeviceExtensions(instance, device, driver) : std::vector<std::string>();
}

DlssAvailability UpscalerHost::dlssOn(const DriverProfile& driver) const {
    return DlssUpscaler::availabilityOn(mDisk, driver, mFolders);
}

const Dlss::Application& UpscalerHost::getDlss() const {
    assert(mDlss.has_value() && "NGX's application asked of a run that never chose DLSS");
    return *mDlss;
}
} // namespace RtxVulkan
