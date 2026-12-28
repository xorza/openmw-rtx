#include "joinedblocks.hpp"

#include <algorithm>
#include <cassert>
#include <span>

#include <components/rtxvulkan/device/bringup/requirements.hpp>

#include "batch.hpp"

namespace Rtx
{
    JoinedBlocks::JoinedBlocks(const DeviceMakers makers, const std::uint32_t slots, const std::uint32_t blockSize,
        const std::uint32_t stride, const std::uint32_t ownFirst, const VkBufferUsageFlags usage,
        const std::string_view name)
        : mOwnFirst(ownFirst)
        , mShared(makers, blockSize, stride, usage, name)
        , mOwn(makers, slots, blockSize, stride, usage, name)
        , mTables(slots)
    {
        if constexpr (sDebugNames)
            mTableName = std::string(name) + " joined blocks";
    }

    void JoinedBlocks::reserve(Batch& batch, const std::uint32_t shared, const std::uint32_t own)
    {
        mShared.reserve(batch, shared);
        mOwn.reserve(batch, own);

        const std::size_t sharedBlocks = mShared.getAddresses().size();
        const std::size_t ownBlocks = mOwn.at(FrameSlot{}).getAddresses().size();
        // Joined at least once, so a scene whose blocks no run reached yet still names a table of null blocks.
        if (sharedBlocks == mJoinedShared && ownBlocks == mJoinedOwn && mTables.at(FrameSlot{}).isWritten())
            return;

        // A block past `ownFirst` would resolve two ids to one place. The ids are vertices, and the
        // vertices that fill `ownFirst` blocks carry their positions, normals and texture
        // coordinates beside these: more memory than any device holds.
        assert(sharedBlocks <= mOwnFirst && "the shared blocks reached the slots' own");

        mJoinedShared = sharedBlocks;
        mJoinedOwn = ownBlocks;
        join(batch);
    }

    void JoinedBlocks::join(Batch& batch)
    {
        for (std::uint32_t slot = 0; slot < mTables.count(); ++slot)
        {
            const std::span<const VkDeviceAddress> shared = mShared.getAddresses();
            const std::span<const VkDeviceAddress> own = mOwn.at(FrameSlot{ slot }).getAddresses();

            mAddresses.assign(mOwnFirst + own.size(), VkDeviceAddress{ 0 });
            std::ranges::copy(shared, mAddresses.begin());
            std::ranges::copy(own, mAddresses.begin() + mOwnFirst);

            mTables.at(FrameSlot{ slot }).write(batch, mAddresses, mTableName);
        }
    }

    VkDeviceSize JoinedBlocks::getBytes() const
    {
        VkDeviceSize total = mShared.getBytes() + mOwn.getBytes();
        for (const BlockTable& table : mTables.live())
            total += table.getBytes();

        return total;
    }
}
