#pragma once

#include <type_traits>
#include <utility>

#include <vulkan/vulkan_core.h>

#include <components/misc/nouniqueaddress.hpp>

#include "result.hpp"

namespace Rtx
{
    /// A Vulkan handle and how it ends, which is all that tells one kind of handle from another:
    /// `Ending::end` ends it, `Ending::parent` is what a `vkCreateX` takes it from. The one
    /// statement of an owning handle's moves, so the three kinds below share them.
    template <class Handle, class Ending>
    class Handled
    {
    public:
        Handled() = default;

        Handled(Ending ending, Handle handle)
            : mEnding(ending)
            , mHandle(handle)
        {
        }

        /// For an ending that needs nothing but the handle: `Root`.
        explicit Handled(Handle handle)
            requires std::is_empty_v<Ending>
            : mHandle(handle)
        {
        }

        ~Handled() { reset(); }

        Handled(const Handled&) = delete;
        Handled& operator=(const Handled&) = delete;

        Handled(Handled&& other) noexcept
            : mEnding(other.mEnding)
            , mHandle(std::exchange(other.mHandle, VK_NULL_HANDLE))
        {
        }

        Handled& operator=(Handled&& other) noexcept
        {
            if (this != &other)
            {
                reset();
                mEnding = other.mEnding;
                mHandle = std::exchange(other.mHandle, VK_NULL_HANDLE);
            }
            return *this;
        }

        Handle get() const { return mHandle; }

        /// One made by `create(parent, &info, allocator, out)`, which is the shape every
        /// `vkCreateX` this backend calls has but the pipelines' — checked, and named by `call`
        /// in the message a failure carries. The string stays: nothing in C++ names a function
        /// pointer's function.
        ///
        /// **Made into a local and adopted only once it succeeded**: a failed create leaves its
        /// output undefined, and an owner it wrote into would end whatever the driver left there.
        template <class Create, class Info>
        static Handled make(const Ending& ending, Create create, const Info& info, const char* call)
        {
            Handle made = VK_NULL_HANDLE;
            ending.check(create(ending.parent(), &info, nullptr, &made), call);
            return Handled(ending, made);
        }

        /// Ends the handle, where there is one.
        void reset()
        {
            if (mHandle != VK_NULL_HANDLE)
                mEnding.end(mHandle);
            mHandle = VK_NULL_HANDLE;
        }

    private:
        OMW_NO_UNIQUE_ADDRESS Ending mEnding{};
        Handle mHandle = VK_NULL_HANDLE;
    };

    /// Ends a handle with `destroy(parent, handle, allocator)` the moment it is let go of.
    template <class Parent, class Handle, class Destroy>
    struct EndedWith
    {
        EndedWith() = default;

        /// Implicit, so an owner is made from the parent it belongs to.
        // A destroyer converts from the parent it destroys through.
        // NOLINTNEXTLINE(google-explicit-constructor)
        EndedWith(Parent parent, Destroy destroy = {})
            : mParent(parent)
            , mDestroy(destroy)
        {
        }

        Parent parent() const { return mParent; }

        /// What a create answered, about a handle the device itself must outlive, which holds no
        /// device to say a loss through.
        void check(VkResult result, const char* call) const { checkVkWithoutDevice(result, call); }

        void end(Handle handle) const { mDestroy(mParent, handle, nullptr); }

        Parent mParent = VK_NULL_HANDLE;
        Destroy mDestroy{};
    };

    /// `Destroy`, a volk entry point, read at the call: a reference, because volk fills its pointers
    /// when the loader is loaded.
    template <auto& Destroy>
    struct Entry
    {
        template <class... Arguments>
        void operator()(Arguments... arguments) const
        {
            Destroy(arguments...);
        }
    };

    /// Ends a handle with no parent with `Destroy(handle, allocator)`.
    template <class Handle, auto& Destroy>
    struct EndedAlone
    {
        void end(Handle handle) const { Destroy(handle, nullptr); }
    };

    /// A handle ended the moment it is let go of, for the few the graveyard cannot outlive: the
    /// timeline's own semaphore and the pipeline cache, which the device takes apart after its
    /// graveyard, and the swapchain, whose surface goes before the device does and which is only
    /// ever remade with the device idle.
    template <class Handle, auto& Destroy>
    using Immediate = Handled<Handle, EndedWith<VkDevice, Handle, Entry<Destroy>>>;

    /// A handle with no parent, ended by `Destroy(handle, allocator)` the moment it is let go of:
    /// the instance and the logical device, which outlive everything made on them and are ended
    /// last. A member declared before everything made on its handle, so that whatever ends the
    /// owner — its destructor or a constructor that throws half way — ends those first and this
    /// last, in the one order.
    template <class Handle, auto& Destroy>
    using Root = Handled<Handle, EndedAlone<Handle, Destroy>>;
}
