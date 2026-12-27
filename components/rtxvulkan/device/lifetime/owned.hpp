#pragma once

#include <bit>
#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/bringup/handled.hpp>
#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>

#include "graveyard.hpp"

namespace Rtx
{
    /// Ends a handle through a graveyard, which knows the device it is made on.
    template <class Handle, auto& Destroy>
    struct Buried
    {
        /// Implicit, so an owner is made from the graveyard its handle ends in.
        // A graveyard converts to the burial its handles wait in.
        // NOLINTNEXTLINE(google-explicit-constructor)
        Buried(Graveyard& graveyard)
            : mGraveyard(&graveyard)
        {
        }

        Buried() = default;

        VkDevice parent() const { return mGraveyard->getDevice().getHandle(); }

        /// What a create answered, as a call on the device it belongs to.
        void check(VkResult result, const char* call) const { checkVk(mGraveyard->getDevice(), result, call); }

        void end(Handle handle) const { mGraveyard->bury(&endNow, std::bit_cast<std::uint64_t>(handle)); }

        static void endNow(VkDevice device, const std::uint64_t handle)
        {
            Destroy(device, std::bit_cast<Handle>(handle), nullptr);
        }

        Graveyard* mGraveyard = nullptr;
    };

    /// A Vulkan handle and the device it belongs to, ended through its graveyard, so the classes holding one default
    /// their moves and no owner has to know whether a submit still reads what it lets go of. `RtxSourceTreeTest` makes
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
