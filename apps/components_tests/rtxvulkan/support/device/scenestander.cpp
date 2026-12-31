#include "scenestander.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <map>
#include <memory>
#include <stdexcept>
#include <thread>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/renderer/sceneholder.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/contentarena.hpp>
#include <components/rtxvulkan/scene/bottomlevelstore.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/testing/bound.hpp>

namespace RtxVulkan::Testing {
namespace {
/// The shape `texture` stands as from its want: a file's levels from there, a bake shaped by what it is made
/// of.
Rtx::ImageShape shapeOf(const Rtx::TextureData& texture) {
    if (texture.mSource == Rtx::TextureSource::File || texture.mSource == Rtx::TextureSource::StandIn) {
        const std::uint8_t first = std::min<std::uint8_t>(
            texture.mWant, static_cast<std::uint8_t>(std::max<std::size_t>(texture.mLevels.size(), 1) - 1)
        );
        const Rtx::MipLevel& top = texture.mLevels[first];
        return Rtx::ImageShape{ .mSource = Rtx::TextureSource::File,
            .mFormat = texture.mFormat,
            .mWidth = top.mWidth,
            .mHeight = top.mHeight,
            .mLevels = static_cast<std::uint8_t>(texture.mLevels.size() - first),
            .mCompanion = texture.getCompanion() };
    }
    constexpr std::uint32_t extent = Rtx::Shaders::GROUND_COMPOSITE_EXTENT;
    return Rtx::ImageShape{ .mSource = texture.mSource,
        .mFormat = texture.mFormat,
        .mWidth = extent,
        .mHeight = extent,
        .mLevels = static_cast<std::uint8_t>(Rtx::levelsTo1x1(extent, extent)) };
}

} // namespace

SceneStander::SceneStander(Rtx::ResidencyDevice& device)
    : mDevice(device)
    , mLedger([&] {
        Rtx::SlotLayout layout;
        layout.mArenaOf = { device.arenaOf(Rtx::SlotKind::Image), device.arenaOf(Rtx::SlotKind::Buffer) };
        return layout;
    }()) {}

SceneStander::~SceneStander() {
    for (const Rtx::BlockIndex block : mBlocks) {
        mDevice.releaseBlock(block);
    }
}

void SceneStander::openFrame(Rtx::ResidencyDevice& device) {
    std::ignore = device.openFrame(mEvents);
    mLedger.collect(mEvents.mFinished);
    for (const Rtx::BlockIndex block : mEvents.mBlocksArrived) {
        mLedger.blockArrived(block);
        mBlocks.push_back(block);
    }
    for (const Rtx::BlockIndex block : mEvents.mBlocksRefused) {
        mLedger.blockRefused(block);
    }
}

Rtx::Slot SceneStander::reserve(
    Rtx::ResidencyDevice& device,
    const Rtx::ClassIndex of,
    const Rtx::SceneSlot scene,
    const Rtx::TextureIndex texture,
    const Rtx::ImageShape& shape
) {
    const Rtx::Slot slot = reserveSlot(device, of);
    mStanding.push_back(Standing{ .mScene = scene, .mTexture = texture, .mSlot = slot, .mShape = shape });
    return slot;
}

Rtx::Slot SceneStander::reserveSlot(Rtx::ResidencyDevice& device, const Rtx::ClassIndex of) {
    if (!mLedger.hasRoom(of)) {
        const Rtx::BlockIndex block
            = mLedger.isLarge(of) ? mLedger.askLarge(of) : mLedger.askChunk(mLedger.getArena(of));
        device.acquireBlock(block, mLedger.getArena(of), mLedger.getBlockBytes(block));
        // The device's thread makes it; a test waits, which no frame does. **Bounded by time, not by a count of
        // yields**: under the gate's lint beside it, 100,000 yields passed before the device's thread ran. A
        // failure in every build, as the harness's waits are, and not an assert, which a release build compiles
        // out and leaves a wait with no end.
        for (const TestingOpenMW::WaitBound bound(std::chrono::seconds(30)); !mLedger.hasRoom(of);) {
            if (bound.passed()) {
                throw std::runtime_error("a block the device never made");
            }
            std::this_thread::yield();
            openFrame(device);
        }
    }
    const Rtx::Slot slot = mLedger.reserve(of, Rtx::SlotOwner{ mNextOwner++ });
    mLedger.commit(slot);
    return slot;
}

void SceneStander::buildStructure(const Rtx::SceneSlot slot, const Rtx::SceneDesc& scene, const Rtx::MeshIndex mesh) {
    const Rtx::MeshRange& range = scene.meshes().getRows()[mesh];
    if (range.getTriangleCount() == 0) {
        return;
    }
    const Rtx::StructureShape shape{ .mTriangles = range.getTriangleCount(),
        .mVertices = range.mVertices.mCount,
        .mRefits = range.mDeformed.has_value() };
    const Rtx::ContentPrice price = mDevice.priceStructure(shape);
    const Rtx::Slot to = reserveSlot(mDevice, mLedger.classOf(Rtx::SlotKind::Buffer, price.mBytes, price.mAlignment));
    mStructures.push_back(StructureStanding{ .mScene = slot, .mMesh = mesh, .mSlot = to });
    mOps.push_back(
        Rtx::BuildStructure{ .mMesh = mesh,
            .mGeneration = scene.meshes().generationOf(mesh),
            .mLoose
            = Rtx::SlotPlace{ .mSlot = to, .mBlock = mLedger.getBlockOf(to), .mOffset = mLedger.getOffsetOf(to) },
            .mBytes = price.mBytes }
    );
}

void SceneStander::structureOperations(
    const Rtx::SceneSlot slot,
    const Rtx::SceneDesc& scene,
    MeshesSeen& seen,
    const bool every
) {
    const Rtx::MeshTable& meshes = scene.meshes();
    if (meshes.getFreedCount() != seen.mFreed) {
        for (const Rtx::MeshIndex gone : meshes.getFreed()) {
            std::erase_if(mStructures, [&](const StructureStanding& standing) {
                if (standing.mScene != slot || standing.mMesh != gone) {
                    return false;
                }
                mOps.push_back(Rtx::DropStructure{ .mMesh = gone, .mFrom = standing.mSlot });
                mFreed.push_back(standing.mSlot);
                return true;
            });
        }
    }
    if (every) {
        for (std::uint32_t at = 0; at < meshes.getRows().size(); ++at) {
            if (meshes.isLive(Rtx::MeshIndex(at))) {
                buildStructure(slot, scene, Rtx::MeshIndex(at));
            }
        }
    } else if (meshes.getRevision() != seen.mRevision) {
        for (const Rtx::MeshIndex arrived : meshes.getArrived()) {
            buildStructure(slot, scene, arrived);
        }
    }
    seen = MeshesSeen{ .mRevision = meshes.getRevision(), .mFreed = meshes.getFreedCount() };
}

void SceneStander::letGo(const Rtx::SceneSlot scene, const Rtx::TextureIndex texture) {
    std::erase_if(mStanding, [&](const Standing& standing) {
        const bool goes = standing.mScene == scene && (texture == sNoRow || standing.mTexture == texture);
        if (goes) {
            mFreed.push_back(standing.mSlot);
        }
        return goes;
    });
}

void SceneStander::setScene(
    Rtx::SceneHolder& holder,
    const Rtx::SceneSlot slot,
    const Rtx::SceneDesc& scene,
    std::span<const Rtx::TextureData> textures
) {
    // What stood of the slot's last scene goes with its build, read up to the last hand-over.
    letGo(slot, sNoRow);
    for (const Rtx::Slot freed : mFreed) {
        mLedger.leave(freed);
        mLedger.retire(freed, mLast);
    }
    mFreed.clear();
    std::erase_if(mQueued, [&](const Queued& queued) { return queued.mScene == slot; });
    std::erase_if(mStructures, [&](const StructureStanding& standing) {
        if (standing.mScene == slot) {
            mLedger.leave(standing.mSlot);
            mLedger.retire(standing.mSlot, mLast);
        }
        return standing.mScene == slot;
    });
    holder.standScene(slot, scene);
    const std::uint32_t at = slot.isWorld() ? 0 : slot.getViewIndex() + 1;
    mFreedSeen[at] = scene.textures().getFreedCount();

    // A build places what it built; a hand-over follows only for something to stand, so a scene of nothing leaves
    // nothing deferred behind a build that waited.
    if (textures.empty() && scene.meshes().getLiveCount() == 0) {
        return;
    }
    extendScene(slot, scene, textures);
    mArrived.clear();
    for (const Queued& queued : mQueued) {
        if (queued.mScene == slot) {
            mArrived.push_back(queued.mTexels);
        }
    }
    std::erase_if(mQueued, [&](const Queued& queued) { return queued.mScene == slot; });
    std::ignore = operationsFor(holder, slot, mArrived, {});
    MeshesSeen& seen = mMeshesSeen[at];
    seen = MeshesSeen{};
    structureOperations(slot, scene, seen, true);
    handedOver(holder.handOver(slot, scene, mOps));
}

void SceneStander::extendScene(
    const Rtx::SceneSlot slot,
    const Rtx::SceneDesc& /*scene*/,
    std::span<const Rtx::TextureData> arrived
) {
    for (const Rtx::TextureData& texture : arrived) {
        mQueued.push_back(Queued{ .mScene = slot, .mTexels = texture });
    }
}

void SceneStander::placeScene(Rtx::SceneHolder& holder, const Rtx::SceneSlot slot, const Rtx::SceneDesc& scene) {
    mArrived.clear();
    for (const Queued& queued : mQueued) {
        if (queued.mScene == slot) {
            mArrived.push_back(queued.mTexels);
        }
    }
    std::erase_if(mQueued, [&](const Queued& queued) { return queued.mScene == slot; });
    // What the scene freed since it was last read, as the device reads it: once its count of freed slots moves.
    std::uint64_t& seen = mFreedSeen[slot.isWorld() ? 0 : slot.getViewIndex() + 1];
    const bool freed = scene.textures().getFreedCount() != seen;
    seen = scene.textures().getFreedCount();
    handOver(holder, slot, scene, freed ? scene.textures().getFreed() : std::span<const Rtx::TextureIndex>{});
}

void SceneStander::handOver(
    Rtx::SceneHolder& holder,
    const Rtx::SceneSlot slot,
    const Rtx::SceneDesc& scene,
    std::span<const Rtx::TextureIndex> freed
) {
    std::ignore = operationsFor(holder, slot, mArrived, freed);
    structureOperations(slot, scene, mMeshesSeen[slot.isWorld() ? 0 : slot.getViewIndex() + 1], false);
    handedOver(holder.handOver(slot, scene, mOps));
}

std::span<const Rtx::ResidencyOp> SceneStander::operationsFor(
    Rtx::ResidencyDevice& device,
    const Rtx::SceneSlot slot,
    std::span<const Rtx::TextureData> textures,
    std::span<const Rtx::TextureIndex> freed
) {
    openFrame(device);
    mOps.clear();

    // What the scene gave back since: what stood of it goes as residency's drops would.
    for (const Rtx::TextureIndex gone : freed) {
        for (const Standing& standing : mStanding) {
            if (standing.mScene == slot && standing.mTexture == gone) {
                mOps.push_back(Rtx::DropImage{ .mTexture = gone, .mFrom = standing.mSlot });
            }
        }
    }
    for (const Rtx::ResidencyOp& op : mOps) {
        letGo(slot, std::get<Rtx::DropImage>(op).mTexture);
    }

    // Every source before every bake, as the device records them; what stood of a slot stood again goes as the
    // hand-over rides.
    mTexels.clear();
    for (const Rtx::TextureData& texture : textures) {
        if (texture.mSource != Rtx::TextureSource::StandIn) {
            mTexels.push_back(texture);
        }
    }
    std::ranges::stable_sort(mTexels, {}, [](const Rtx::TextureData& texture) {
        return texture.mSource == Rtx::TextureSource::File      ? 0
            : texture.mSource == Rtx::TextureSource::SpriteBake ? 1
                                                                : 2;
    });
    for (const Rtx::TextureData& texture : mTexels) {
        // A sprite's bake is shaped as its source stands, which stood ahead of it.
        Rtx::ImageShape shape = shapeOf(texture);
        if (texture.mSource == Rtx::TextureSource::SpriteBake) {
            const Rtx::TextureIndex source = std::get<Rtx::TextureIndex>(texture.mFrom);
            const auto stood = std::ranges::find_if(mStanding, [&](const Standing& standing) {
                return standing.mScene == slot && standing.mTexture == source;
            });
            assert(stood != mStanding.end() && "a sprite's bake stood with no source standing");
            shape = stood->mShape;
            shape.mSource = Rtx::TextureSource::SpriteBake;
            shape.mFormat = texture.mFormat;
            shape.mCompanion = Rtx::TextureCompanion::Neutral;
        }
        const std::optional<Rtx::ContentPrice> price = device.priceImage(shape);
        if (!price.has_value()) {
            continue;
        }
        std::optional<Rtx::Slot> from;
        for (const Standing& standing : mStanding) {
            if (standing.mScene == slot && standing.mTexture == texture.mSlot) {
                from = standing.mSlot;
            }
        }
        if (from.has_value()) {
            letGo(slot, texture.mSlot);
        }
        const Rtx::ClassIndex of = mLedger.classOf(Rtx::SlotKind::Image, price->mBytes, price->mAlignment);
        const Rtx::Slot to = reserve(device, of, slot, texture.mSlot, shape);
        mOps.push_back(
            Rtx::StandImage{ .mTexture = texture.mSlot,
                .mTo
                = Rtx::SlotPlace{ .mSlot = to, .mBlock = mLedger.getBlockOf(to), .mOffset = mLedger.getOffsetOf(to) },
                .mBytes = mLedger.getStrideBytes(of),
                .mLevel = texture.mSource == Rtx::TextureSource::File ? texture.mWant : std::uint8_t{ 0 },
                .mFrom = from,
                .mTexels = &texture }
        );
    }
    return mOps;
}

void SceneStander::handedOver(const Rtx::DeviceEpoch epoch) {
    mLast = epoch;
    for (const Rtx::Slot freed : mFreed) {
        mLedger.leave(freed);
        mLedger.retire(freed, epoch);
    }
    mFreed.clear();
}

namespace {
/// One a renderer the binary shares, kept for the run as the renderer is, and let go of before it.
std::map<const Rtx::ResidencyDevice*, std::unique_ptr<SceneStander>>& standers() {
    static std::map<const Rtx::ResidencyDevice*, std::unique_ptr<SceneStander>> held;
    return held;
}
} // namespace

SceneStander& standerOf(Rtx::ResidencyDevice& renderer) {
    std::unique_ptr<SceneStander>& stander = standers()[&renderer];
    if (stander == nullptr) {
        stander = std::make_unique<SceneStander>(renderer);
    }
    return *stander;
}

void releaseStanders() {
    standers().clear();
}

void releaseStanderOf(const Rtx::ResidencyDevice& renderer) {
    standers().erase(&renderer);
}

Rtx::ArenaIndex ArenaDevice::arenaOf(const Rtx::SlotKind kind) const {
    return mDevice.getContent().arenaOf(kind);
}

std::optional<Rtx::ContentPrice> ArenaDevice::priceImage(const Rtx::ImageShape& shape) const {
    return Texture::price(mDevice, shape);
}

Rtx::ContentPrice ArenaDevice::priceStructure(const Rtx::StructureShape& shape) const {
    return BottomLevelStore::price(mDevice, shape);
}

Rtx::ContentBudget ArenaDevice::openFrame(Rtx::DeviceEvents& events) {
    events.clear();
    mDevice.getContent().collect(events.mBlocksArrived, events.mBlocksRefused);
    events.mFinished = Rtx::DeviceEpoch{ .mValue = mDevice.getTimeline().getKnownFinished() };
    return Rtx::ContentBudget{ .mCapBytes = std::uint64_t{ 1 } << 40 };
}

Rtx::DeviceEpoch ArenaDevice::
    handOver(Rtx::SceneSlot /*slot*/, const Rtx::SceneDesc& /*scene*/, std::span<const Rtx::ResidencyOp> /*ops*/) {
    Crash::fatal("a scene handed over to a test's arena, which executes its own operations");
}

Rtx::DeviceEpoch ArenaDevice::retireEpoch() const {
    return Rtx::DeviceEpoch{ .mValue = mDevice.getTimeline().getNext() };
}

void ArenaDevice::acquireBlock(const Rtx::BlockIndex block, const Rtx::ArenaIndex arena, const std::uint64_t bytes) {
    mDevice.getContent().acquire(block, arena, bytes);
}

void ArenaDevice::awaitBlocks() {
    mDevice.getContent().awaitIdle();
}

void ArenaDevice::releaseBlock(const Rtx::BlockIndex block) {
    mDevice.getContent().release(block);
}
} // namespace RtxVulkan::Testing
