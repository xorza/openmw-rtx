#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include <components/rtx/base/deviceepoch.hpp>
#include <components/rtx/base/index.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/residency/residencydevice.hpp>
#include <components/rtx/residency/residencyop.hpp>
#include <components/rtx/residency/slotledger.hpp>
#include <components/rtx/scene/slot.hpp>

namespace Rtx {
class SceneDesc;
class SceneHolder;
} // namespace Rtx

namespace RtxVulkan {
class Device;
} // namespace RtxVulkan

namespace RtxVulkan::Testing {
/// **What a GPU test stands a scene's textures and structures with**: the textures it describes and every mesh's
/// structure stood whole in slots of a ledger of its own, as residency would issue them, with no plan, cap or feed
/// between — a test of what the device makes of an operation, not of what residency decides. Each texture from its
/// want (`TextureData::mWant`), a bake from its description, each structure built loose and left so. One a
/// renderer, kept across the tests that share it.
class SceneStander {
public:
    explicit SceneStander(Rtx::ResidencyDevice& device);

    SceneStander(const SceneStander&) = delete;
    SceneStander& operator=(const SceneStander&) = delete;

    /// Gives back every block it was given: what is bound in them is the dead images of what it stood.
    ~SceneStander();

    /// The slot's first build, then every mesh's structure and `textures` stood and the scene placed where there
    /// are any: what stood of the slot's last scene retires.
    void setScene(
        Rtx::SceneHolder& holder,
        Rtx::SceneSlot slot,
        const Rtx::SceneDesc& scene,
        std::span<const Rtx::TextureData> textures
    );

    /// `arrived` stood by the next `placeScene`, beside what arrived in the scene.
    void extendScene(Rtx::SceneSlot slot, const Rtx::SceneDesc& scene, std::span<const Rtx::TextureData> arrived);

    /// One hand-over: what arrived appended, its meshes' structures built and the freed meshes' dropped, what
    /// `extendScene` queued stood, and the scene placed.
    void placeScene(Rtx::SceneHolder& holder, Rtx::SceneSlot slot, const Rtx::SceneDesc& scene);

    /// **The operations that stand `textures` in `slot`'s scene**, and drop what stood of `freed`, valid until the
    /// next call, for a caller that executes them itself (`TextureArray::execute`); `handedOver` then says the
    /// epoch they rode.
    std::span<const Rtx::ResidencyOp> operationsFor(
        Rtx::ResidencyDevice& device,
        Rtx::SceneSlot slot,
        std::span<const Rtx::TextureData> textures,
        std::span<const Rtx::TextureIndex> freed = {}
    );
    void handedOver(Rtx::DeviceEpoch epoch);

private:
    struct Standing {
        Rtx::SceneSlot mScene;
        Rtx::TextureIndex mTexture = sNoRow;
        Rtx::Slot mSlot;
        Rtx::ImageShape mShape;
    };

    struct StructureStanding {
        Rtx::SceneSlot mScene;
        Rtx::MeshIndex mMesh = sNoRow;
        Rtx::Slot mSlot;
    };

    /// What a slot's hand-overs last read of its scene's meshes: the revision, and the count of freed rows.
    struct MeshesSeen {
        std::uint64_t mRevision = 0;
        std::uint64_t mFreed = 0;
    };

    /// Appends to `mOps` the drops of what stood of the meshes `scene` freed since `seen`, and the builds of those
    /// that arrived, or of every mesh it holds where `every`.
    void structureOperations(Rtx::SceneSlot slot, const Rtx::SceneDesc& scene, MeshesSeen& seen, bool every);
    void buildStructure(Rtx::SceneSlot slot, const Rtx::SceneDesc& scene, Rtx::MeshIndex mesh);

    /// Opens a frame: what finished collected, blocks arrived, the device's events read.
    void openFrame(Rtx::ResidencyDevice& device);

    /// A slot of `of` reserved, asking the device for a block and waiting for it where none has room.
    Rtx::Slot reserveSlot(Rtx::ResidencyDevice& device, Rtx::ClassIndex of);
    Rtx::Slot reserve(
        Rtx::ResidencyDevice& device,
        Rtx::ClassIndex of,
        Rtx::SceneSlot scene,
        Rtx::TextureIndex texture,
        const Rtx::ImageShape& shape
    );

    /// One hand-over of what `extendScene` queued, dropping what stood of `freed`.
    void handOver(
        Rtx::SceneHolder& holder,
        Rtx::SceneSlot slot,
        const Rtx::SceneDesc& scene,
        std::span<const Rtx::TextureIndex> freed
    );

    /// Lets every slot of `scene` go, or only `texture`'s, retired at the epoch the next hand-over rides.
    void letGo(Rtx::SceneSlot scene, Rtx::TextureIndex texture);

    Rtx::ResidencyDevice& mDevice;
    Rtx::SlotLedger mLedger;
    std::vector<Rtx::BlockIndex> mBlocks;
    Rtx::DeviceEvents mEvents;
    Rtx::DeviceEpoch mLast;
    std::vector<Standing> mStanding;
    std::vector<StructureStanding> mStructures;

    /// What the next hand-over stands, each a copy of the test's description spanning the test's storage.
    struct Queued {
        Rtx::SceneSlot mScene;
        Rtx::TextureData mTexels;
    };

    std::vector<Queued> mQueued;
    std::vector<Rtx::TextureData> mArrived;
    std::vector<Rtx::TextureData> mTexels;
    std::vector<Rtx::ResidencyOp> mOps;
    std::vector<Rtx::Slot> mFreed;
    std::uint32_t mNextOwner = 0;

    /// The scene's count of freed slots as each slot's hand-over last read it, and its meshes, the world's first.
    std::map<std::uint32_t, std::uint64_t> mFreedSeen;
    std::map<std::uint32_t, MeshesSeen> mMeshesSeen;
};

/// The stander kept beside `renderer`, one a renderer the binary shares.
SceneStander& standerOf(Rtx::ResidencyDevice& renderer);

/// Lets every stander go, giving its blocks back: before the renderers they stand on go.
void releaseStanders();

/// Lets `renderer`'s go, where it has one: before a renderer of a suite's own goes.
void releaseStanderOf(const Rtx::ResidencyDevice& renderer);

/// **The device's content arena as a device residency hands operations to**, for a test that stands textures in an
/// array of its own and executes them itself: prices and blocks the device's, and no scene to hand over.
class ArenaDevice final : public Rtx::ResidencyDevice {
public:
    explicit ArenaDevice(const Device& device)
        : mDevice(device) {}

    Rtx::ArenaIndex arenaOf(Rtx::SlotKind kind) const override;
    std::optional<Rtx::ContentPrice> priceImage(const Rtx::ImageShape& shape) const override;
    Rtx::ContentPrice priceStructure(const Rtx::StructureShape& shape) const override;
    Rtx::ContentBudget openFrame(Rtx::DeviceEvents& events) override;
    Rtx::DeviceEpoch handOver(
        Rtx::SceneSlot slot,
        const Rtx::SceneDesc& scene,
        std::span<const Rtx::ResidencyOp> ops
    ) override;
    Rtx::DeviceEpoch retireEpoch() const override;
    void acquireBlock(Rtx::BlockIndex block, Rtx::ArenaIndex arena, std::uint64_t bytes) override;
    void releaseBlock(Rtx::BlockIndex block) override;
    void awaitBlocks() override;

private:
    const Device& mDevice;
};
} // namespace RtxVulkan::Testing
