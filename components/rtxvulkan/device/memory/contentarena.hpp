#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <volk.h>

#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/containers/slotledger.hpp>
#include <components/rtx/threads/ownedby.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>

#include "chunksupply.hpp"
#include "memory.hpp"

namespace Rtx
{
    class Device;

    /// **The device memory content stands in** (`docs/architecture.md`, "Device memory"): blocks of the memory types
    /// the core knows as arenas, made and freed on the supply's thread and named by the core's ledger, which says what
    /// stands where. The arena maps a block to its memory and decides nothing; what its blocks come to is the
    /// allocator's count of content (`MemoryBudget::contentCap`).
    class ContentArena
    {
    public:
        /// Reads the memory type an image of a texture and a structure's buffer stand in, which each is the lowest of
        /// video memory alone that the device places such a resource in.
        ContentArena(const Device& device, MemoryAllocator& allocator);

        ContentArena(const ContentArena&) = delete;
        ContentArena& operator=(const ContentArena&) = delete;

        /// Gives back every block it holds, through the supply.
        ~ContentArena();

        ArenaIndex arenaOf(SlotKind kind) const { return mArenaOf[static_cast<std::size_t>(kind)]; }

        /// A block of `bytes` in `arena`, answered by a later `collect`.
        void acquire(BlockIndex block, ArenaIndex arena, VkDeviceSize bytes);

        /// Gives `block` back, which nothing stands in.
        void release(BlockIndex block);

        /// What the supply made or refused since the last call, into `arrived` and `refused`.
        void collect(std::vector<BlockIndex>& arrived, std::vector<BlockIndex>& refused);

        /// The memory `block` is, which has arrived.
        const DeviceMemory& getBlock(BlockIndex block) const;

        /// The buffer over the whole of `block`, which has arrived, where its arena stands structures: what a
        /// structure's slot is a range of, at the slot's offset.
        VkBuffer getBuffer(BlockIndex block) const;

        /// Whether nothing asked or given back is on the supply's thread, and the wait until it is: what a run that
        /// compares frames waits on (`ResidencyDevice::awaitBlocks`).
        bool isIdle() const { return mSupply.isIdle(); }
        void awaitIdle() const { mSupply.awaitIdle(); }

    private:
        /// One block that arrived: its memory, and where its arena stands structures, a buffer over all of it, made as
        /// the block arrives and let go of as it goes back.
        struct Block
        {
            DeviceMemory mMemory;
            Owned<VkBuffer, vkDestroyBuffer> mBuffer;
        };

        /// The frame's thread, which asks for blocks, gives them back and reads them: the supply's thread makes them
        /// and touches nothing here.
        OwnedBy mThread;

        const Device& mDevice;
        ChunkSupply mSupply;
        std::array<ArenaIndex, sSlotKindCount> mArenaOf{};
        RowVector<std::optional<Block>, BlockIndex> mBlocks;

        /// The arena each block was asked in.
        RowVector<ArenaIndex, BlockIndex> mBlockArenas;
        std::vector<BlockMade> mMade;
    };
}
