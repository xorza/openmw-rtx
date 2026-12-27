#pragma once

#include <bit>
#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/bringup/handled.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>

namespace Rtx
{
    class Device;

    /// Ends one handle of `device`'s, given as its 64 bits: what the graveyard calls once no
    /// submit can read the handle any more.
    using EndHandle = void (*)(const Device& device, std::uint64_t handle);

    /// The `VkDevice` behind `device`, for this header, which the device's own includes.
    VkDevice vulkanHandleOf(const Device& device);

    /// Hands `handle` to `device`'s graveyard, which ends it with `end` once every submit made so
    /// far, and the next, has run. `Graveyard::bury`, reached from a header that cannot name it.
    void buryHandle(const Device& device, EndHandle end, std::uint64_t handle);

    /// Ends a handle of `device`'s through its graveyard.
    template <class Handle, auto& Destroy>
    struct Buried
    {
        /// Implicit, so an owner is made from the device it belongs to.
        // A device converts to the burial its handles wait in.
        // NOLINTNEXTLINE(google-explicit-constructor)
        Buried(const Device& device)
            : mDevice(&device)
        {
        }

        Buried() = default;

        VkDevice parent() const { return vulkanHandleOf(*mDevice); }

        /// What a create answered, as a call on the device it belongs to.
        void check(VkResult result, const char* call) const { checkVk(*mDevice, result, call); }

        void end(Handle handle) const { buryHandle(*mDevice, &endNow, std::bit_cast<std::uint64_t>(handle)); }

        static void endNow(const Device& device, const std::uint64_t handle)
        {
            Destroy(vulkanHandleOf(device), std::bit_cast<Handle>(handle), nullptr);
        }

        const Device* mDevice = nullptr;
    };

    /// A Vulkan handle and the device it belongs to, ended through the device's graveyard: the one place
    /// `vkDestroyX(device, handle, allocator)` is spelled, so the classes holding one default their moves
    /// and no owner has to know whether a submit still reads what it lets go of. `RtxSourceTreeTest` makes
    /// the next class adopt it, and names the calls this shape cannot take.
    ///
    /// **Deferred and never immediate**, because a handle a command buffer can name may be let go of while
    /// the queue still runs it: a resize replacing its targets, a scene replaced, a pipeline a failed
    /// compile leaves half made. What the device itself must outlive is `Immediate`.
    ///
    /// @tparam Destroy the function that ends it: a reference, because volk's entry points are
    ///         pointers it fills when the loader is loaded, and are read at the call.
    template <class Handle, auto& Destroy>
    using Owned = Handled<Handle, Buried<Handle, Destroy>>;
}
