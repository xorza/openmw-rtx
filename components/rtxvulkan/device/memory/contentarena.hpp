#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <volk.h>

#include <components/common/containers/rowvector.hpp>
#include <components/rtx/residency/slotledger.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/threads/ownedby.hpp>

#include "chunksupply.hpp"
#include "devicemakers.hpp"
#include "memory.hpp"

namespace Threads {
class ThreadSystem;
}

namespace RtxVulkan {
/// **The device memory content stands in** (`docs/memory.md`, "Device memory"): blocks of the memory types
/// the core knows as arenas, made and freed on the supply's thread and named by the core's ledger, which says what
/// stands where. The arena maps a block to its memory and decides nothing; what its blocks come to is the
/// allocator's count of content (`MemoryBudget::contentCap`).
class ContentArena {
public:
    /// Reads the memory type an image of a texture and a structure's buffer stand in, which each is the lowest of
    /// video memory alone that the device places such a resource in.
    ContentArena(Threads::ThreadSystem& threads, DeviceMakers makers);

    ContentArena(const ContentArena&) = delete;
    ContentArena& operator=(const ContentArena&) = delete;

    /// Gives back every block it holds, through the supply.
    ~ContentArena();

    Rtx::ArenaIndex arenaOf(Rtx::SlotKind kind) const { return mArenaOf[static_cast<std::size_t>(kind)]; }

    /// A block of `bytes` in `arena`, answered by a later `collect`.
    void acquire(Rtx::BlockIndex block, Rtx::ArenaIndex arena, VkDeviceSize bytes);

    /// Gives `block` back, which nothing stands in.
    void release(Rtx::BlockIndex block);

    /// What the supply made or refused since the last call, into `arrived` and `refused`.
    void collect(std::vector<Rtx::BlockIndex>& arrived, std::vector<Rtx::BlockIndex>& refused);

    /// The memory `block` is, which has arrived.
    const DeviceMemory& getBlock(Rtx::BlockIndex block) const;

    /// The buffer over the whole of `block`, which has arrived, where its arena stands structures: what a
    /// structure's slot is a range of, at the slot's offset.
    VkBuffer getBuffer(Rtx::BlockIndex block) const;

    /// Whether nothing asked or given back is on the supply's thread, and the wait until it is: what a run that
    /// compares frames waits on (`ResidencyDevice::awaitBlocks`).
    bool isIdle() const { return mSupply.isIdle(); }

    void awaitIdle() const { mSupply.awaitIdle(); }

private:
    /// One block that arrived: its memory, and where its arena stands structures, a buffer over all of it, made as
    /// the block arrives and let go of as it goes back.
    struct Block {
        DeviceMemory mMemory;
        Owned<VkBuffer, vkDestroyBuffer> mBuffer;
    };

    /// The frame's thread, which asks for blocks, gives them back and reads them: the supply's thread makes them
    /// and touches nothing here.
    Threads::OwnedBy mThread;

    Graveyard& mGraveyard;
    ChunkSupply mSupply;
    std::array<Rtx::ArenaIndex, Rtx::sSlotKindCount> mArenaOf{};
    RowVector<std::optional<Block>, Rtx::BlockIndex> mBlocks;

    /// The arena each block was asked in.
    RowVector<Rtx::ArenaIndex, Rtx::BlockIndex> mBlockArenas;
    std::vector<BlockMade> mMade;
};
} // namespace RtxVulkan
