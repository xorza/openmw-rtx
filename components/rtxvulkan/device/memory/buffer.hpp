#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <utility>

#include <volk.h>

#include <components/misc/result.hpp>
#include <components/rtx/containers/emptying.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/rtxvulkan/device/lifetime/readstamp.hpp>

#include "devicemakers.hpp"
#include "imageuse.hpp"
#include "memory.hpp"

namespace Rtx
{
    class LogicalDevice;

    /// Which memory a buffer is made in — the kinds this renderer uses, named rather than
    /// spelled as a property bitmask at every call site.
    enum class BufferKind
    {
        /// Memory the device reads and the host cannot: everything a shader owns and every
        /// structure built for it.
        DeviceLocal,

        /// Video memory the host rewrites — every table a frame writes, the interface's and the
        /// debug lines' vertices — written through `Uploads` alone, by copies staged ahead of what
        /// reads it, and never read by the host. The owner keeps one per frame in flight, so a write
        /// never lands under a submit still reading it.
        HostWritten,

        /// Host memory a copy is staged through: written by the host once, read by the device across the
        /// bus, never read back. Write-combined, because a stream of writes fills it faster than cached
        /// memory, which reads each line in before it is written over: sixteen megabytes in 0.39 ms
        /// against 0.94, on the frame a cell arrives.
        Staging,

        /// Host memory the device writes and the host reads back — a count, a report, a picture.
        /// Cached, which a read runs at the memory's speed: a frame's picture copied out of the
        /// write-combined kind ran at 290 MB/s, 28 ms for one picture, against 0.12.
        ReadBack,

        /// Host memory the device writes past its own caches and the host reads as the queue left
        /// it, even after a hang that flushed nothing: AMD's device-coherent, uncached kind, where
        /// `VK_AMD_device_coherent_memory` is enabled. The buffer markers' alone.
        Markers,
    };

    /// Whether the host reads what a buffer of `kind` holds (`Buffer::map`): cached memory and AMD's
    /// uncached kind, and never write-combined memory, which a read crawls through, or memory the host
    /// cannot see. **Every kind answers**, as it answers what memory it is made in: a kind added without
    /// saying was a read asserted away.
    constexpr bool readsOnHost(const BufferKind kind)
    {
        switch (kind)
        {
            case BufferKind::ReadBack:
            case BufferKind::Markers:
                return true;
            case BufferKind::DeviceLocal:
            case BufferKind::HostWritten:
            case BufferKind::Staging:
                return false;
        }

        return false;
    }

    /// A `VkBuffer` and the allocation behind it.
    class Buffer final
    {
    public:
        /// A slot with nothing in it yet, which is what a table holds before it is first grown.
        Buffer() = default;

        /// @param use the frame's targets or other essential memory, which is never refused.
        /// @param size may be nought: Vulkan has no zero-sized buffer, so a table with nothing in it is made
        ///        one byte long, which its descriptor needs and nothing in it has to read; a table never
        ///        made was an address of nought in the frame block, a lost device with no message.
        /// @param usage what the device does with it. `TRANSFER_DST` is added for a table the host writes
        ///        (`BufferKind::HostWritten`), which a staged write copies into, and for no other kind.
        /// @param name what a capture and a validation message call it.
        static Buffer make(MemoryUse use, DeviceMakers makers, BufferKind kind, VkDeviceSize size,
            VkBufferUsageFlags usage, std::string_view name);

        /// What a buffer of `kind` and `size` bytes for `usage` takes of the memory it is made in: the size the
        /// driver asks of it as `make` makes it, with the usage its kind adds, which is what the allocator counts it
        /// at.
        static VkDeviceSize bytesFor(
            const LogicalDevice& device, BufferKind kind, VkDeviceSize size, VkBufferUsageFlags usage);

        /// What the device asks of the memory a buffer of `size` bytes and `usage` is bound to: its size there, its
        /// alignment and the kinds of memory it takes, asked without making one.
        static VkMemoryRequirements requirementsFor(
            const LogicalDevice& device, VkDeviceSize size, VkBufferUsageFlags usage);

        /// A buffer of `size` bytes for `usage`, as one is made and as its memory is asked about: the one spelling
        /// of it, for a buffer made here and one an arena makes over a block of its own.
        static VkBufferCreateInfo createInfoOf(VkDeviceSize size, VkBufferUsageFlags usage);

        /// `make`, as essential memory, for each kind by name.
        static Buffer deviceLocal(
            DeviceMakers makers, VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);
        static Buffer hostWritten(
            DeviceMakers makers, VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);
        static Buffer staging(DeviceMakers makers, VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);
        static Buffer readBack(DeviceMakers makers, VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);

        /// Leaves `other` as a default-made buffer is — no handle, size, address or stamp — so the
        /// husk answers nothing about the buffer it no longer holds: every member empties as it moves.
        Buffer(Buffer&& other) noexcept = default;

        /// Buries what this held in the order its going does, then takes `other` as the move does (`takeOver`).
        Buffer& operator=(Buffer&& other) noexcept
        {
            takeOver(*this, std::move(other));
            return *this;
        }
        ~Buffer() = default;

        VkBuffer getHandle() const { return mHandle.get(); }
        VkDeviceSize getSize() const { return mSize; }

        /// The range the buffer was placed in.
        const DeviceMemory& getMemory() const { return mMemory; }

        bool isEmpty() const { return mHandle.get() == VK_NULL_HANDLE; }

        /// Which memory this is in, so what grows it makes the same kind.
        BufferKind getKind() const { return mKind; }

        /// Says the next submit names this buffer. `addressFor` and `describe` say it as they
        /// hand the buffer out, and `copyTo` and `Uploads::write` for a copy's ends; this is for a
        /// hand-out by handle nothing else covers — a vertex buffer bound. What `isIdle` checks a
        /// host write against.
        void nameForNext() const
        {
            assert(!isEmpty() && "a submit named on a buffer nobody made");
            mRead->nameFor(mTimeline->getNext());
        }

        /// The last value a submit naming this buffer signals, or nought where nothing has.
        std::uint64_t getNamedUntil() const { return mRead->getNamedUntil(); }

        /// Whether every submit that names this buffer has run — what a host write of it asserts.
        /// `ReadStamp::isIdle` says what a stamp for a submit not yet made means.
        bool isIdle() const;

        /// The submits that name this buffer, which a wait for it waits out (`CommandPool::awaitRead`).
        const ReadStamp& getReadStamp() const { return mRead.get(); }

        /// The GPU-side address, for a caller that compares or asserts on it and hands it to no recording
        /// — `addressFor` is for the rest. Only valid when the buffer was created with
        /// `VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT`, which is asserted. Taken once at creation, because
        /// the frame block carries many of them a frame.
        VkDeviceAddress getDeviceAddress() const
        {
            assert((mAddressable || mHandle.get() == VK_NULL_HANDLE) && "an address of a buffer not created for one");

            return mAddress;
        }

        /// The address as a recording takes it: names this buffer for the next submit, which is
        /// the one every recording this backend makes rides — a frame's own buffer, a placement, the
        /// interface, a deferred batch, a `submitAndWait`.
        VkDeviceAddress addressFor() const;

        /// The whole buffer as a descriptor, naming it for the next submit as `addressFor` does.
        VkDescriptorBufferInfo describe() const;

        /// `range` bytes of it from `offset`, for a pass that hands each of several dispatches its
        /// own part of one buffer.
        VkDescriptorBufferInfo describe(VkDeviceSize offset, VkDeviceSize range) const;

        /// The dependency between one use of the whole buffer and the next, for a caller collecting
        /// a run of them into one `Barriers`.
        VkBufferMemoryBarrier2 describeBarrier(const BufferUse& from, const BufferUse& to) const;

        /// The same, recorded on its own.
        void transition(VkCommandBuffer commands, const BufferUse& from, const BufferUse& to) const;

        /// Zeroes the first `bytes` on the queue, as a clear write, which is what `Use::sBufferClearWrite`
        /// orders against. Needs `TRANSFER_DST`.
        void clear(VkCommandBuffer commands, VkDeviceSize bytes = VK_WHOLE_SIZE) const;

        /// Copies the first `bytes` into the start of `into`, as a copy write.
        void copyTo(VkCommandBuffer commands, const Buffer& into, VkDeviceSize bytes) const;

        /// Records the dependency a host read of what the device wrote needs: a fence's access
        /// scope covers device access only, so a `map` after a wait can read what the caches
        /// happened to hold. Synchronization validation sees no `memcpy`, so a missing one shows
        /// up as a figure that is occasionally wrong. Recorded by whoever wrote the buffer.
        void orderForHostRead(VkCommandBuffer commands) const;

        /// Writes `bytes` from the start of the buffer inline in the command stream, in queue order,
        /// for the few hundred bytes a frame's constants are: ordered after `readers`' last read and
        /// write of it and before their next. One buffer then serves every frame.
        void updateInline(VkCommandBuffer commands, const BufferUse& readers, std::span<const std::byte> bytes) const;

        /// The whole buffer in main memory, for a caller that reads it back: a kind the host reads alone
        /// (`readsOnHost`), which is asserted.
        void* map() const
        {
            assert(readsOnHost(mKind) && "a read of memory that is written and never read back");

            return mMemory.map();
        }

        /// `count` elements of the buffer at `offset` bytes in, to be written in place and never read, for
        /// a caller that produces the bytes where they land; `writeAt` is this for a caller that already
        /// holds them. Asserts that no submit still reads the buffer: a write into one a submit may still
        /// read goes through the queue, by `Uploads::write` or `updateInline`. A staging block's or a read-back
        /// buffer's: a host-written buffer is written through `Uploads`.
        template <class T>
        std::span<T> writable(VkDeviceSize offset, VkDeviceSize count) const
        {
            assert(mKind != BufferKind::HostWritten && "a host-written buffer written past `Uploads`");
            assert(isIdle() && "a host write over a buffer a submit still reads");

            void* const mapped = mMemory.map();
            assert(mapped != nullptr && "a write to a buffer the host cannot reach");
            assert(offset + count * sizeof(T) <= mSize);

            return std::span<T>(reinterpret_cast<T*>(static_cast<std::byte*>(mapped) + offset), count);
        }

        /// Copies `data` to `offset` bytes in.
        ///
        /// **Nothing at all for nothing**: an empty span's data may be null, and `memcpy` is
        /// undefined on a null pointer whatever the size — a scene with no lamps writes its light
        /// table so.
        template <class T>
        void writeAt(VkDeviceSize offset, std::span<const T> data) const
        {
            if (data.empty())
                return;

            std::memcpy(writable<T>(offset, data.size()).data(), data.data(), data.size_bytes());
        }

        template <class T>
        void write(std::span<const T> data) const
        {
            writeAt(0, data);
        }

    private:
        /// The handle alone, named and bound to nothing: what `make` begins with.
        Buffer(
            DeviceMakers makers, BufferKind kind, VkDeviceSize size, VkBufferUsageFlags usage, std::string_view name);

        /// Binds `memory` on `device`, and takes the address where the buffer has one.
        void bind(const LogicalDevice& device, DeviceMemory&& memory);

        /// What the stamp is read against. Null for an empty buffer.
        Emptying<const Timeline*> mTimeline;

        /// Which holds the mapping of a buffer the host reaches: mapping is not free, so the
        /// allocation takes its pointer once and hands it out. Before the handle, so the handle is
        /// buried first as the buffer goes.
        DeviceMemory mMemory;

        Owned<VkBuffer, vkDestroyBuffer> mHandle;

        Emptying<VkDeviceSize> mSize;
        Emptying<BufferKind> mKind;
        Emptying<bool> mAddressable;
        Emptying<VkDeviceAddress> mAddress;

        Emptying<ReadStamp> mRead;
    };
}
