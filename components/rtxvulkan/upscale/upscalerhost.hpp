#pragma once

#include <optional>
#include <string>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/dlss/dlss.hpp>
#include <components/upscaling/upscaling.hpp>

#include "dlssapplication.hpp"
#include "dlssupscaler.hpp"

namespace Disk {
class FileSystem;
}

namespace Rtx {
struct HostFolders;
} // namespace Rtx

namespace RtxVulkan {
struct DriverProfile;

/// **What the run's upscaler needs of the instance and of the device before either is made**, since an extension
/// can be enabled of neither after. Made ahead of the instance and outliving the device: NGX keeps the pointers it
/// is handed. A run that chose another upscaler asks for nothing, and no folder is made for it.
class UpscalerHost {
public:
    UpscalerHost(Disk::FileSystem& disk, Upscaling::UpscalerChoice choice, const Rtx::HostFolders& folders);

    UpscalerHost(const UpscalerHost&) = delete;
    UpscalerHost& operator=(const UpscalerHost&) = delete;
    ~UpscalerHost() = default;

    Upscaling::UpscalerChoice getChoice() const { return mChoice; }

    /// The instance's extensions the upscaler's runtime needs: each is enabled where the loader offers it.
    std::vector<std::string> instanceExtensions() const;

    /// The extensions its runtime needs of `device`, each enabled where the device offers it.
    std::vector<std::string> deviceExtensions(
        VkInstance instance,
        VkPhysicalDevice device,
        const DriverProfile& driver
    ) const;

    /// Whether DLSS runs on a device of `driver`, whatever the run chose (`DlssUpscaler::availabilityOn`).
    DlssAvailability dlssOn(const DriverProfile& driver) const;

    /// What NGX is told of the application, in a run that chose DLSS.
    const Dlss::Application& getDlss() const;

private:
    Disk::FileSystem& mDisk;
    Upscaling::UpscalerChoice mChoice;

    /// Where DLSS's files are among the host's folders: the runtime folder the launcher downloads the feature
    /// library into, and the game's own.
    DlssLibrary::Folders mFolders;

    std::optional<Dlss::Application> mDlss;
};
} // namespace RtxVulkan
