#include "residency.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/texturehands.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/scene.h>

namespace Rtx
{
    namespace
    {
        /// The first level whose longer side is `side` texels or fewer, and the coarsest the chain has where none is.
        std::uint8_t floorLevelOf(const ImageShape& shape, const std::uint32_t side)
        {
            std::uint8_t level = 0;
            std::uint32_t longer = std::max(shape.mWidth, shape.mHeight);
            while (longer > side && level + 1 < shape.mLevels)
            {
                longer = std::max(longer >> 1, 1u);
                ++level;
            }
            return level;
        }

        /// Every demanded tier, the most protected first: the order the issue walks them in.
        constexpr std::array sDemandedTiers{ HoldTier::Forced, HoldTier::Near, HoldTier::Shown, HoldTier::Hidden };
        static_assert(sDemandedTiers.size() == static_cast<std::size_t>(HoldTier::Kept), "a demanded tier left out");

        /// The slot a texture stands in and its level: what stands while texels for another are on their way too.
        std::optional<TextureStands> standingOf(const TextureResident& texture)
        {
            if (const auto* stands = std::get_if<TextureStands>(&texture.mStanding))
                return *stands;
            if (const auto* arriving = std::get_if<TextureArriving>(&texture.mStanding))
                return arriving->mNow;
            return std::nullopt;
        }

        /// The slot what stands would give up, none where nothing stands.
        std::optional<Slot> slotOf(const std::optional<TextureStands>& stands)
        {
            return stands.has_value() ? std::optional(stands->mSlot) : std::nullopt;
        }

        /// Whether every layer a chunk's composite reads stands: its diffuse slots, the neutral texel aside.
        bool layersStand(const RowVector<TexturePlanRow, TextureIndex>& textures, const SceneDesc& described,
            const MaterialIndex chunk)
        {
            const Material& material = described.materials().getRows()[chunk];
            return std::ranges::all_of(
                material.mLayers.in(described.materials().getLayers()), [&](const MaterialLayer& layer) {
                    return layer.mDiffuse == Shaders::TEXTURE_NEUTRAL
                        || textures[TextureIndex(layer.mDiffuse)].mStanding.has_value();
                });
        }

        std::optional<std::uint8_t> standingLevelOf(const TextureResident& texture)
        {
            const std::optional<TextureStands> stands = standingOf(texture);
            return stands.has_value() ? std::optional(stands->mLevel) : std::nullopt;
        }

        /// The finest level a texture stands at or has texels on their way for, nothing where neither.
        std::optional<std::uint8_t> finestLevelOf(const TextureResident& texture)
        {
            const std::optional<std::uint8_t> standing = standingLevelOf(texture);
            const auto* arriving = std::get_if<TextureArriving>(&texture.mStanding);
            if (arriving == nullptr)
                return standing;
            return std::min(arriving->mToLevel, standing.value_or(arriving->mToLevel));
        }

        std::optional<Slot> slotOf(const StructureResident& structure)
        {
            return std::visit(
                []<class S>(const S& standing) -> std::optional<Slot> {
                    if constexpr (std::is_same_v<S, NotStanding> || std::is_same_v<S, StandingFailed>)
                        return std::nullopt;
                    else
                        return standing.mSlot;
                },
                structure.mStanding);
        }

        ClassIndex structureClassOf(const StructureResident& structure)
        {
            return std::holds_alternative<StructureTight>(structure.mStanding) ? structure.mTightClass
                                                                               : structure.mLooseClass;
        }

        /// Whether what stands is not what the plan gives: an arrival, a raise, a lowering or a drop to come.
        bool textureWaits(const TexturePlanRow& texture)
        {
            return texture.mPlanned != texture.mStanding;
        }

        bool structureWaits(const StructurePlanRow& structure)
        {
            return structure.mPlanned != structure.mStands;
        }

        /// Whether a demanded structure's tight copy is still to be made.
        bool structureTightens(const StructureResident& structure, const StructurePlanRow& plan)
        {
            const auto* loose = std::get_if<StructureLoose>(&structure.mStanding);
            return loose != nullptr && loose->mTightBytes.has_value() && isDemanded(plan.mTier);
        }

        /// The bits of an owner that name its scene, and what they are for the scene at `scene`.
        constexpr std::uint32_t sSceneOfOwner = 0xffu << 24;

        constexpr std::uint32_t ownersOf(const std::uint8_t scene)
        {
            return std::uint32_t{ scene } << 24;
        }

        /// The owner a slot's ledger entry packs: the scene's place, whether a structure, and the row.
        struct OwnerParts
        {
            std::uint8_t mScene = 0;
            bool mStructure = false;
            std::uint32_t mRow = 0;
        };

        OwnerParts partsOf(const SlotOwner owner)
        {
            const auto packed = static_cast<std::uint32_t>(owner);
            return OwnerParts{ .mScene = static_cast<std::uint8_t>(packed >> 24),
                .mStructure = ((packed >> 23) & 1u) != 0,
                .mRow = packed & ((1u << 23) - 1) };
        }
    }

    Residency::Residency(const ResidencyDevice& device, const SlotLayout& layout)
        : mLedger([&] {
            SlotLayout arenas = layout;
            arenas.mArenaOf = { device.arenaOf(SlotKind::Image), device.arenaOf(SlotKind::Buffer) };
            return arenas;
        }())
        , mPlan(mLedger.getLayout())
    {
        mScenes.reserve(sScenesMost);
        mUnhanded.reserve(sScenesMost);
    }

    Residency::Scene* Residency::findScene(const SceneSlot slot)
    {
        const auto found
            = std::ranges::find_if(mScenes, [&](const Scene& scene) { return scene.mActive && scene.mSlot == slot; });
        return found != mScenes.end() ? &*found : nullptr;
    }

    const Residency::Scene* Residency::findScene(const SceneSlot slot) const
    {
        const auto found
            = std::ranges::find_if(mScenes, [&](const Scene& scene) { return scene.mActive && scene.mSlot == slot; });
        return found != mScenes.end() ? &*found : nullptr;
    }

    Residency::Scene& Residency::sceneOf(const SceneSlot slot)
    {
        Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a scene residency was never told of");
        return *scene;
    }

    std::uint8_t Residency::indexOf(const Scene& scene) const
    {
        return static_cast<std::uint8_t>(&scene - mScenes.data());
    }

    SlotOwner Residency::ownerOf(const std::uint8_t scene, const bool structure, const std::uint32_t row)
    {
        assert(row < (1u << 23) && "a row past what an owner packs");
        return SlotOwner{ ownersOf(scene) | (structure ? 1u << 23 : 0u) | row };
    }

    void Residency::addScene(const SceneSlot slot)
    {
        assert(findScene(slot) == nullptr && "a scene added twice");
        const auto free = std::ranges::find_if(mScenes, [](const Scene& scene) { return !scene.mActive; });
        if (free != mScenes.end())
        {
            *free = Scene{ .mSlot = slot, .mActive = true };
            return;
        }
        assert(mScenes.size() < sScenesMost && "more scenes than residency stands");
        mScenes.push_back(Scene{ .mSlot = slot, .mActive = true });
    }

    void Residency::forgetScene(const SceneSlot slot, TextureFeed& feed, const ResidencyDevice& device)
    {
        // **Retired as the device buries the scene's images**, which nothing issued reads again: at the last epoch a
        // hand-over rode they were free while a trace of this scene submitted since still read them, sound only where
        // every trace follows its scene's own hand-over.
        const DeviceEpoch until = device.retireEpoch();
        const auto retire = [&](const Slot standing) {
            mLedger.leave(standing);
            mLedger.retire(standing, until);
        };
        Scene& scene = sceneOf(slot);
        std::erase(mUnhanded, ownersOf(indexOf(scene)));
        for (TextureResident& texture : scene.mTextures)
        {
            if (const auto* arriving = std::get_if<TextureArriving>(&texture.mStanding))
                feed.forget(arriving->mTicket);
            if (const std::optional<TextureStands> stands = standingOf(texture))
                retire(stands->mSlot);
            keepMade(texture);
        }
        for (const StructureResident& structure : scene.mStructures)
            if (const std::optional<Slot> standing = slotOf(structure))
                retire(*standing);
        for (const OwedDrop& owed : scene.mDropsOwed)
            retire(owed.mSlot);
        scene = Scene{};
        giveBack(feed);
        mPlanStale = true;
    }

    void Residency::openFrame(ResidencyDevice& device, TextureFeed& feed, const std::chrono::duration<double> sinceLast)
    {
        assert(!mFrameOpen && "a residency frame opened inside another");
        mFrameOpen = true;
        mClock += sinceLast;
        ++mTick;
        const ContentBudget budget = device.openFrame(mEvents);
        mLedger.collect(mEvents.mFinished);
        for (const BlockIndex block : mEvents.mBlocksArrived)
            mLedger.blockArrived(block);
        for (const BlockIndex block : mEvents.mBlocksRefused)
            mLedger.blockRefused(block);
        mReport.mBlocksRefused = static_cast<std::uint32_t>(mEvents.mBlocksRefused.size());
        if (!mEvents.mBlocksRefused.empty())
            mBlocks.refused(mLedger.count().mBytesHeld);
        else if (!mEvents.mBlocksArrived.empty())
            mBlocks.arrived();

        for (const TightSize& tight : mEvents.mTightSizes)
        {
            Scene* const scene = findScene(tight.mScene);
            if (scene == nullptr || !scene->mStructures.holds(tight.mMesh))
                continue;
            StructureResident& structure = scene->mStructures[tight.mMesh];
            auto* loose = std::get_if<StructureLoose>(&structure.mStanding);
            if (structure.mGeneration != tight.mGeneration || loose == nullptr)
                continue;
            loose->mTightBytes = tight.mBytes;
            structure.mTightClass = mLedger.classOf(SlotKind::Buffer, tight.mBytes, structure.mLoosePrice.mAlignment);
            mPlanStale = true;
        }

        // **What arrives for a tenant that left is dropped in one place**: a ticket is never issued twice, and a row's
        // arrival keeps the ticket it waits on. What it made goes back to the feed, as every completion done with.
        while (std::optional<FeedArrival> arrival = feed.take())
        {
            const FeedRequest& request = arrival->mRequest;
            const auto waits = [&]() -> TextureArriving* {
                if (request.mScene >= mScenes.size() || !mScenes[request.mScene].mActive
                    || !mScenes[request.mScene].mTextures.holds(request.mTexture))
                    return nullptr;
                auto* const waiting
                    = std::get_if<TextureArriving>(&mScenes[request.mScene].mTextures[request.mTexture].mStanding);
                return waiting != nullptr && waiting->mTicket == request.mTicket ? waiting : nullptr;
            };
            TextureArriving* const arriving = waits();
            if (arriving == nullptr)
            {
                if (auto* const made = std::get_if<FeedMade>(&arrival->mOutcome))
                    mDoneWith.push_back(std::move(*made));
                continue;
            }
            Scene& scene = mScenes[request.mScene];
            TextureResident& texture = scene.mTextures[request.mTexture];
            assert(texture.mGeneration == request.mGeneration && "a ticket outlived its row's tenant");
            if (auto* failed = std::get_if<FeedFailed>(&arrival->mOutcome))
            {
                if (arriving->mNow.has_value())
                    scene.mDropsOwed.push_back(
                        OwedDrop{ .mTexture = request.mTexture, .mSlot = arriving->mNow->mSlot });
                scene.mFailed.push_back(FailedRow{ .mTexture = request.mTexture,
                    .mGeneration = texture.mGeneration,
                    .mWhy = std::move(failed->mWhy) });
                texture.mDeferred.reset();
                stand(scene, request.mTexture, StandingFailed{ .mCause = failed->mCause });
                mPlanStale = true;
                continue;
            }
            // **A deferred row stands as it stood before it was asked, and is asked again**: nothing is wrong with
            // its file, so it is no failure, and the wait grows as a refused block's does (`ArenaBlocks::refused`).
            if (std::holds_alternative<FeedDeferred>(arrival->mOutcome))
            {
                const std::optional<TextureStands> stood = arriving->mNow;
                texture.mDeferred = Deferral::after(texture.mDeferred, mTick);
                if (stood.has_value())
                    stand(scene, request.mTexture, *stood);
                else
                    stand(scene, request.mTexture, NotStanding{});
                continue;
            }
            texture.mDeferred.reset();

            // **Texels made in another shape than planned stand as they are**: the classes are priced again and the
            // plan run again, so the slot reserved holds what arrived.
            auto& made = std::get<FeedMade>(arrival->mOutcome);
            if (made.mShape != texture.mShape)
            {
                shapeTexture(scene, request.mTexture, made.mShape, device);
                mPlanStale = true;
                if (scene.mClassAt[request.mTexture][scene.mTexturePlans[request.mTexture].mFloor].isNone())
                {
                    if (arriving->mNow.has_value())
                        scene.mDropsOwed.push_back(
                            OwedDrop{ .mTexture = request.mTexture, .mSlot = arriving->mNow->mSlot });
                    scene.mFailed.push_back(FailedRow{ .mTexture = request.mTexture,
                        .mGeneration = texture.mGeneration,
                        .mWhy = "the device holds none of its shape" });
                    mDoneWith.push_back(std::move(made));
                    stand(scene, request.mTexture, StandingFailed{ .mCause = Refused::Texture });
                    continue;
                }
            }
            arriving->mMade = std::move(made);
        }
        giveBack(feed);

        mSpent = Shares{ .mUploadBytes = 0, .mCopyBytes = 0, .mBuildTriangles = 0, .mTightCopies = 0 };
        mReport.mOpsIssued = 0;
        mReport.mLevelSteps = 0;
        mReport.mBytesUploaded = 0;
        mReport.mBytesUploadedAgain = 0;
        mReport.mBytesCopied = 0;
        mReport.mTrianglesBuilt = 0;
        mReport.mTightCopies = 0;
        mReport.mDrainsAbandoned = 0;
        mReport.mDrainWaitsOnScene = false;
        // **The plan is run again where an input moved**: the cap here, the device's or what a refused block holds it
        // to; a row's tier, want or tenant as a scene is handed over; a tight size, a shape or a failure above. What
        // arrived or stood moves no input.
        const std::uint64_t cap = mBlocks.capUnder(budget.mCapBytes);
        if (mReport.mCapBytes != cap)
            mPlanStale = true;
        mReport.mCapBytes = cap;
    }

    void Residency::shapeTexture(
        Scene& scene, const TextureIndex row, const ImageShape& shape, const ResidencyDevice& device)
    {
        LevelClasses& classes = scene.mClassAt[row];
        assert(shape.mLevels <= classes.size() && "a shape of more levels than a chain holds");
        scene.mTextures[row].mShape = shape;
        classes.fill(sNoRow);
        for (std::uint8_t level = 0; level < shape.mLevels; ++level)
        {
            const std::optional<ContentPrice> price = device.priceImage(shape.from(level));
            classes[level]
                = price.has_value() ? mLedger.classOf(SlotKind::Image, price->mBytes, price->mAlignment) : sNoRow;
        }

        TexturePlanRow& plan = scene.mTexturePlans[row];
        plan.mLevels = shape.mLevels;
        plan.mFloor = shape.mSource == TextureSource::File || shape.mSource == TextureSource::SpriteBake
            ? floorLevelOf(shape, sFloorSide)
            : 0;
        if (plan.mWanted.has_value() && *plan.mWanted >= shape.mLevels)
            plan.mWanted = shape.mLevels - 1;
    }

    void Residency::keepMade(TextureResident& texture)
    {
        if (auto* const arriving = std::get_if<TextureArriving>(&texture.mStanding);
            arriving != nullptr && arriving->mMade.has_value())
            mDoneWith.push_back(std::move(*arriving->mMade));
    }

    void Residency::giveBack(TextureFeed& feed)
    {
        for (FeedMade& made : mIssued)
            feed.giveBack(std::move(made));
        mIssued.clear();
        for (FeedMade& made : mDoneWith)
            feed.giveBack(std::move(made));
        mDoneWith.clear();
    }

    void Residency::stand(Scene& scene, const TextureIndex row, TextureStanding standing)
    {
        TextureResident& texture = scene.mTextures[row];
        keepMade(texture);
        texture.mStanding = std::move(standing);
        TexturePlanRow& plan = scene.mTexturePlans[row];
        plan.mStanding = standingLevelOf(texture);
        if (std::holds_alternative<StandingFailed>(texture.mStanding))
            plan.mKind = PlanRowKind::Failed;
    }

    void Residency::stand(Scene& scene, const MeshIndex row, const StructureStanding standing)
    {
        StructureResident& structure = scene.mStructures[row];
        structure.mStanding = standing;
        StructurePlanRow& plan = scene.mStructurePlans[row];
        plan.mStands = slotOf(structure).has_value();
        plan.mClass = structureClassOf(structure);
    }

    bool Residency::mirrors(const Scene& scene)
    {
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            const TextureResident& texture = scene.mTextures[row];
            const TexturePlanRow& plan = scene.mTexturePlans[row];
            if (plan.mStanding != standingLevelOf(texture) || plan.mLevels != texture.mShape.mLevels
                || (plan.mKind == PlanRowKind::Failed) != std::holds_alternative<StandingFailed>(texture.mStanding))
                return false;
        }
        for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
        {
            const StructureResident& structure = scene.mStructures[row];
            const StructurePlanRow& plan = scene.mStructurePlans[row];
            if (plan.mStands != slotOf(structure).has_value() || plan.mClass != structureClassOf(structure))
                return false;
        }
        return true;
    }

    SlotPlace Residency::placeOf(const Slot slot) const
    {
        return SlotPlace{ .mSlot = slot, .mBlock = mLedger.getBlockOf(slot), .mOffset = mLedger.getOffsetOf(slot) };
    }

    Slot Residency::reserve(const ClassIndex of, const SlotOwner owner)
    {
        const Slot slot = mLedger.reserve(of, owner);
        mReserved.push_back(slot);
        return slot;
    }

    void Residency::retireAfter(const Slot slot)
    {
        // **Left at once**, so a drain's next move this hand-over does not take the slot again: it stays live in the
        // ledger until the epoch is known, and a move of it was issued once per round of `issueMoves` until the share
        // ran out, every copy after the first from a slot its tenant had left.
        mLedger.leave(slot);
        mFreed.push_back(slot);
    }

    void Residency::resetTexture(Scene& scene, const TextureIndex row, TextureFeed& feed)
    {
        TextureResident& texture = scene.mTextures[row];
        if (const auto* arriving = std::get_if<TextureArriving>(&texture.mStanding))
            feed.forget(arriving->mTicket);
        if (const std::optional<TextureStands> stands = standingOf(texture))
        {
            mOps.push_back(DropImage{ .mTexture = row, .mFrom = stands->mSlot });
            retireAfter(stands->mSlot);
        }
        keepMade(texture);
        texture = TextureResident{};
        scene.mTexturePlans[row] = TexturePlanRow{};
        mPlanStale = true;
    }

    void Residency::resetStructure(Scene& scene, const MeshIndex row)
    {
        StructureResident& structure = scene.mStructures[row];
        if (const std::optional<Slot> slot = slotOf(structure))
        {
            mOps.push_back(DropStructure{ .mMesh = row, .mFrom = *slot });
            retireAfter(*slot);
        }
        structure = StructureResident{};
        scene.mStructurePlans[row] = StructurePlanRow{};
        mPlanStale = true;
    }

    std::optional<std::string> Residency::describeShape(
        Scene& scene, const TextureTable& table, const TextureIndex row, const ResidencyDevice& device)
    {
        const TextureRow& described = table.getRows()[row];
        TextureResident& texture = scene.mTextures[row];
        TexturePlanRow& plan = scene.mTexturePlans[row];
        const auto failed = [&](std::string why) {
            stand(scene, row, StandingFailed{ .mCause = Refused::Texture });
            return std::optional(std::move(why));
        };
        if (const FileTexture* const file = std::get_if<FileTexture>(&described.mSource))
        {
            if (file->mImage == nullptr)
                return failed(std::string(sNoImage));
            // **A file in the wrong slot says so**, as the upload's own check words it: a normal map's BC5 read
            // as a colour is a known format, not an unreadable file.
            if (file->mFormat == TextureFormat::Unnamed)
            {
                const Result<void, std::string> uploadable = checkUploadable(*file->mImage, described.mEncoding);
                return failed(uploadable.isOk() ? std::string("its format is not one this renderer uploads")
                                                : uploadable.error());
            }
            shapeTexture(scene, row, shapeOfFile(*file->mImage, file->mPartner.get(), described.mEncoding), device);
        }
        else if (const SpriteLightTexture* const bake = std::get_if<SpriteLightTexture>(&described.mSource))
        {
            // Shaped as its source stands, which the source's own resident says once it is synced.
            const TextureIndex source = bake->mBakedFrom;
            const FileTexture* const from
                = table.isLive(source) ? std::get_if<FileTexture>(&table.getRows()[source].mSource) : nullptr;
            if (from == nullptr || from->mSpriteLight != row)
                return failed("no file of its own is held to bake from");
            plan.mBakedFrom = source;
            texture.mBakedFromGeneration = table.generationOf(source);
            return std::nullopt;
        }
        else
        {
            const auto& ground = std::get<GroundTexture>(described.mSource);
            constexpr std::uint32_t extent = Shaders::GROUND_COMPOSITE_EXTENT;
            const bool gloss = ground.mMap == GroundMap::Gloss;
            texture.mGroundOf = ground.mGroundOf;
            shapeTexture(scene, row,
                ImageShape{ .mSource = gloss ? TextureSource::GroundGloss : TextureSource::GroundComposite,
                    .mFormat = gloss ? TextureFormat::Bc7Unorm : TextureFormat::Bc7Srgb,
                    .mWidth = extent,
                    .mHeight = extent,
                    .mLevels = static_cast<std::uint8_t>(levelsTo1x1(extent, extent)) },
                device);
        }
        if (!scene.mClassAt[row][plan.mFloor].isNone())
            return std::nullopt;
        return failed(std::format("it is {} by {} texels, which this device holds no image of", texture.mShape.mWidth,
            texture.mShape.mHeight));
    }

    void Residency::syncTextures(Scene& scene, const HandOver& handing)
    {
        const TextureTable& table = handing.mScene.textures();
        const auto rows = table.getRows();
        if (rows.size() > scene.mTextures.size())
        {
            scene.mTextures.resize(rows.size());
            scene.mTexturePlans.resize(rows.size());
            scene.mClassAt.resize(rows.size());
        }

        // **A ground composite waiting to be made holds its layers at its own tier**: it is made of them, and a layer
        // held at the cache's tier alone was dropped where the cap was tight, which left the composite waiting for
        // good, "not yet asked" at every stop of the handheld's tour. Gathered first, so a layer's tier is taken once.
        // **And a sprite's light bake holds its source at its own**, made of it as a composite is of its layers: a
        // source another wearer of the file had let fall to the cache's tier left the bake unplanned beside it.
        mLayerTiers.assign(scene.mTextures.size(), HoldTier::Unheld);
        const MaterialTable& materials = handing.mScene.materials();
        for (std::uint32_t at = 0; at < rows.size(); ++at)
        {
            // As the table describes the row, which a composite taken this hand-over is not yet synced as.
            const TextureIndex row(at);
            if (!table.isLive(row) || !isDemanded(table.getTier(row)))
                continue;
            if (const SpriteLightTexture* const bake = std::get_if<SpriteLightTexture>(&rows[row].mSource);
                bake != nullptr && bake->mBakedFrom.at() < mLayerTiers.size())
                mLayerTiers[bake->mBakedFrom.at()] = std::min(mLayerTiers[bake->mBakedFrom.at()], table.getTier(row));
            const GroundTexture* const ground = std::get_if<GroundTexture>(&rows[row].mSource);
            if (ground == nullptr)
                continue;
            const TexturePlanRow& composite = scene.mTexturePlans[row];
            const bool same
                = composite.mKind != PlanRowKind::Empty && scene.mTextures[row].mGeneration == table.generationOf(row);
            if (same && (composite.mKind == PlanRowKind::Failed || composite.mStanding.has_value()))
                continue;
            const HoldTier tier = table.getTier(row);
            for (const MaterialLayer& layer : materials.getRows()[ground->mGroundOf].mLayers.in(materials.getLayers()))
                if (layer.mDiffuse != Shaders::TEXTURE_NEUTRAL && layer.mDiffuse < mLayerTiers.size())
                    mLayerTiers[layer.mDiffuse] = std::min(mLayerTiers[layer.mDiffuse], tier);
        }

        for (std::uint32_t at = 0; at < scene.mTextures.size(); ++at)
        {
            const TextureIndex row(at);
            TextureResident& texture = scene.mTextures[row];
            TexturePlanRow& plan = scene.mTexturePlans[row];
            const bool live = at < rows.size() && table.isLive(row);
            if (plan.mKind != PlanRowKind::Empty && (!live || table.generationOf(row) != texture.mGeneration))
                resetTexture(scene, row, handing.mFeed);
            if (!live)
                continue;

            if (plan.mKind == PlanRowKind::Empty)
            {
                plan.mKind = PlanRowKind::Weighed;
                texture.mGeneration = table.generationOf(row);
                if (std::optional<std::string> why = describeShape(scene, table, row, handing.mDevice))
                    scene.mFailed.push_back(
                        FailedRow{ .mTexture = row, .mGeneration = texture.mGeneration, .mWhy = std::move(*why) });
                mPlanStale = true;
            }
            if (plan.mKind == PlanRowKind::Failed)
                continue;

            const HoldTier tier = std::min(table.getTier(row), mLayerTiers[at]);
            if (tier != plan.mTier)
            {
                plan.mTier = tier;
                mPlanStale = true;
            }
            if (plan.mLevels != 0)
            {
                std::optional<std::uint8_t> want = table.getWant(row);
                // A composite stands whole.
                if (texture.mGroundOf != sNoRow)
                    want = 0;
                else if (want.has_value())
                    want = std::min(*want, static_cast<std::uint8_t>(plan.mLevels - 1));
                takeWant(texture, plan, want);
            }

            // What a demanded texture stands finer than its want is the cache's, by when the want last reached it.
            const bool pastItsWant = isDemanded(tier) && plan.mStanding.has_value() && plan.mWanted.has_value()
                && *plan.mStanding < *plan.mWanted;
            if (tier != HoldTier::Unheld && !pastItsWant)
                plan.mLastHeld = mTick;
        }

        // **A sprite's light bake is shaped as its source stands**, read once every source is synced: a bake whose
        // source went is a bake of nothing.
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            TexturePlanRow& bake = scene.mTexturePlans[row];
            if (bake.mKind != PlanRowKind::Weighed || bake.mBakedFrom == sNoRow)
                continue;
            const TextureIndex from = bake.mBakedFrom;
            if (scene.mTexturePlans[from].mKind != PlanRowKind::Weighed
                || scene.mTextures[from].mGeneration != scene.mTextures[row].mBakedFromGeneration)
            {
                resetTexture(scene, row, handing.mFeed);
                bake.mKind = PlanRowKind::Weighed;
                scene.mTextures[row].mGeneration = table.generationOf(row);
                stand(scene, row, StandingFailed{ .mCause = Refused::Texture });
                scene.mFailed.push_back(FailedRow{ .mTexture = row,
                    .mGeneration = scene.mTextures[row].mGeneration,
                    .mWhy = "the texture it bakes is no longer held" });
                continue;
            }
            ImageShape shape = scene.mTextures[from].mShape;
            shape.mSource = TextureSource::SpriteBake;
            shape.mFormat = TextureFormat::Rgba8Unorm;
            shape.mCompanion = TextureCompanion::Neutral;
            if (shape == scene.mTextures[row].mShape)
                continue;
            shapeTexture(scene, row, shape, handing.mDevice);
            bake.mWanted = shape.mLevels - 1;
            mPlanStale = true;
        }
    }

    void Residency::takeWant(TextureResident& texture, TexturePlanRow& plan, const std::optional<std::uint8_t> want)
    {
        if (want == plan.mWanted)
        {
            texture.mFallingTo.reset();
            return;
        }
        // A fall is a want coarser than the one before it. A want that follows none, a row's first and one that
        // comes after nobody asked, falls from nothing and is taken as it is.
        if (want.has_value() && plan.mWanted.has_value() && *want > *plan.mWanted)
        {
            if (texture.mFallingTo != want)
            {
                texture.mFallingTo = want;
                texture.mFellAt = mClock;
            }
            // A fall that lowers nothing has nothing to hold.
            const std::optional<std::uint8_t> finest = finestLevelOf(texture);
            const bool lowersNothing = !finest.has_value() || *finest >= *want;
            if (!lowersNothing && mClock - texture.mFellAt < sWantHold)
                return;
        }
        plan.mWanted = want;
        texture.mFallingTo.reset();
        mPlanStale = true;
    }

    void Residency::syncStructures(Scene& scene, const HandOver& handing)
    {
        const MeshTable& table = handing.mScene.meshes();
        const auto rows = table.getRows();
        if (rows.size() > scene.mStructures.size())
        {
            scene.mStructures.resize(rows.size());
            scene.mStructurePlans.resize(rows.size());
        }
        for (std::uint32_t at = 0; at < scene.mStructures.size(); ++at)
        {
            const MeshIndex row(at);
            StructureResident& structure = scene.mStructures[row];
            StructurePlanRow& plan = scene.mStructurePlans[row];
            const bool live = at < rows.size() && table.isLive(row);
            if (plan.mKind != PlanRowKind::Empty && (!live || table.generationOf(row) != structure.mGeneration))
                resetStructure(scene, row);
            if (!live)
                continue;

            if (plan.mKind == PlanRowKind::Empty)
            {
                plan.mKind = PlanRowKind::Weighed;
                structure.mGeneration = table.generationOf(row);
                const MeshRange& mesh = rows[row];
                structure.mShape = StructureShape{ .mTriangles = mesh.getTriangleCount(),
                    .mVertices = mesh.mVertices.mCount,
                    .mRefits = mesh.mDeformed.has_value() };
                if (structure.mShape.mTriangles > 0)
                {
                    structure.mLoosePrice = handing.mDevice.priceStructure(structure.mShape);
                    structure.mLooseClass = mLedger.classOf(
                        SlotKind::Buffer, structure.mLoosePrice.mBytes, structure.mLoosePrice.mAlignment);
                    plan.mClass = structure.mLooseClass;
                }
                mPlanStale = true;
            }

            const HoldTier tier = table.getTier(row);
            if (tier != plan.mTier)
            {
                plan.mTier = tier;
                mPlanStale = true;
            }
            if (tier != HoldTier::Unheld)
                plan.mLastHeld = mTick;
        }
    }

    void Residency::plan()
    {
        mPlanScenes.clear();
        for (Scene& scene : mScenes)
        {
            assert(mirrors(scene) && "a row the plan reads says another thing than its resident");
            mPlanScenes.push_back(
                PlanScene{ .mTextures = RowSpan<TexturePlanRow, TextureIndex>(scene.mTexturePlans.items()),
                    .mClassAt = scene.mClassAt.rows(),
                    .mStructures = RowSpan<StructurePlanRow, MeshIndex>(scene.mStructurePlans.items()) });
        }
        const PlanResult planned = mPlan.run(mLedger, mPlanScenes, mReport.mCapBytes);
        mReport.mPlannedBytes = planned.mPlannedBytes;
        mReport.mDemandedBytes = planned.mDemandedBytes;
        mReport.mStarvedTextures = planned.mStarvedTextures;
        mReport.mStarvedStructures = planned.mStarvedStructures;
        mReport.mBelowWant = planned.mBelowWant;
        mPlanStale = false;
    }

    bool Residency::ensureRoom(const ClassIndex of, const std::optional<Slot> leaving)
    {
        // **No operation of a hand-over gives back a slot the hand-over reserved** (`NullDevice::give`,
        // `SlotLedger::leave`): a drain's move earlier in it wrote what this would leave, a structure whose tight
        // copy is due or a texture whose arrival came, and the operation waits a hand-over as it would for room.
        // Issued, it left a slot that was not live: a view's scene handed over while a drain waited on it stopped a
        // debug build, and a release build's slab counted a live slot too few until the hand-over returned.
        if (leaving.has_value() && mLedger.isReserved(*leaving))
            return false;
        if (mLedger.hasRoom(of))
            return true;
        const bool gives
            = leaving.has_value() && mLedger.getStrideBytes(of) < mLedger.getStrideBytes(mLedger.getClassOf(*leaving));
        // **A chunk on its way is room on its way**: nothing drains and no transit chunk is wanted beside it. A card's
        // thread answers a block frames after it was asked, and each of those frames asked one more chunk in transit
        // for the same want.
        if (mLedger.isChunkAsked(mLedger.getArena(of)))
            return false;
        // Where the arena has every chunk the plan stands in, none is asked: content of a class with room to spare
        // moves, out of its emptiest slab (`SlotLedger::drainFor`).
        // **A drain that cannot go on is no drain**, and the transit chunk is wanted as though none were: one waiting
        // on a scene nobody hands over, or on room its slots' class lost to the arrivals, waited for good beside a
        // composite the handheld's tour never stood, with half its budget free. One that drains already
        // (`DrainAnswer::Pending`), a slot of another scene's on its way to that scene's hand-over among them, is
        // waited on: its room comes at a collect.
        const ArenaIndex arena = mLedger.getArena(of);
        const std::uint64_t chunks = std::uint64_t{ mLedger.getChunkCount(arena) } * mLedger.getLayout().mChunkBytes;
        const std::size_t place = mLedger.getLayout().placeOf(arena);
        if (!mLedger.isLarge(of) && chunks >= mPlan.getCounts().chunkBytesIn(arena)
            && (mDrainStalled[place]
                || mLedger.drainFor(
                       arena, mLedger.getSlabPieces(of), OwnerSet{ .mMask = sSceneOfOwner, .mValues = mUnhanded })
                    == DrainAnswer::None))
            mBlocks.wantTransit(place, gives ? ArenaBlocks::RoomUse::Gives : ArenaBlocks::RoomUse::Takes);
        return false;
    }

    void Residency::issueDrops(Scene& scene, TextureFeed& feed)
    {
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            if (const TexturePlanRow& plan = scene.mTexturePlans[row];
                plan.mKind != PlanRowKind::Weighed || plan.mPlanned.has_value())
                continue;
            // **A deferral lapses with the plan's want of the row**: one kept past it had a row wanted again long after
            // a shortage counted as deferred, which no change of cells waits for.
            TextureResident& texture = scene.mTextures[row];
            texture.mDeferred.reset();
            if (std::holds_alternative<NotStanding>(texture.mStanding))
                continue;
            if (const auto* arriving = std::get_if<TextureArriving>(&texture.mStanding))
                feed.forget(arriving->mTicket);
            if (const std::optional<TextureStands> stands = standingOf(texture))
            {
                mOps.push_back(DropImage{ .mTexture = row, .mFrom = stands->mSlot });
                retireAfter(stands->mSlot);
            }
            stand(scene, row, NotStanding{});
        }
        for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
        {
            if (const StructurePlanRow& plan = scene.mStructurePlans[row]; plan.mPlanned || !plan.mStands)
                continue;
            const Slot slot = *slotOf(scene.mStructures[row]);
            mOps.push_back(DropStructure{ .mMesh = row, .mFrom = slot });
            retireAfter(slot);
            stand(scene, row, NotStanding{});
        }
    }

    void Residency::issueLowerings(Scene& scene, TextureFeed& feed, const Shares& shares)
    {
        // A plan that moved while texels were on their way asks again for what it gives now; what stands meanwhile
        // stands on.
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            const auto* arriving = std::get_if<TextureArriving>(&scene.mTextures[row].mStanding);
            if (arriving == nullptr || scene.mTexturePlans[row].mPlanned == arriving->mToLevel)
                continue;
            feed.forget(arriving->mTicket);
            stand(scene, row,
                arriving->mNow.has_value() ? TextureStanding(*arriving->mNow) : TextureStanding(NotStanding{}));
        }

        // Lowerings, which make room: the coarser levels copied on the device into a slot of their class.
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            const TexturePlanRow& plan = scene.mTexturePlans[row];
            if (!plan.mPlanned.has_value() || !plan.mStanding.has_value() || *plan.mPlanned <= *plan.mStanding)
                continue;
            const auto* stands = std::get_if<TextureStands>(&scene.mTextures[row].mStanding);
            if (stands == nullptr)
                continue;
            const ClassIndex of = scene.mClassAt[row][*plan.mPlanned];
            if (mSpent.mCopyBytes >= shares.mCopyBytes || !ensureRoom(of, stands->mSlot))
                continue;
            const Slot to = reserve(of, ownerOf(indexOf(scene), false, row.at()));
            mOps.push_back(StandImage{ .mTexture = row,
                .mGeneration = scene.mTextures[row].mGeneration,
                .mTo = placeOf(to),
                .mBytes = mLedger.getStrideBytes(of),
                .mLevel = *plan.mPlanned,
                .mFrom = stands->mSlot,
                .mFromLevel = stands->mLevel });
            retireAfter(stands->mSlot);
            stand(scene, row, TextureStands{ .mLevel = *plan.mPlanned, .mSlot = to });
            mSpent.mCopyBytes += mLedger.getStrideBytes(of);
            mReport.mBytesCopied += mLedger.getStrideBytes(of);
        }
    }

    void Residency::issueMoves(Scene& scene, const Shares& shares)
    {
        // What a drain empties, under the copy share: the same level into a slot of the same class elsewhere. **The
        // scene's own slots, past another's**: a slab of two scenes' slots empties in the frame both are handed over,
        // where each waited a frame on the other's next slot.
        const std::array<std::uint32_t, 1> own{ ownersOf(indexOf(scene)) };
        while (
            const std::optional<Slot> moving = mLedger.nextToMove(OwnerSet{ .mMask = sSceneOfOwner, .mValues = own }))
        {
            const OwnerParts owner = partsOf(mLedger.getOwnerOf(*moving));
            const ClassIndex of = mLedger.getClassOf(*moving);
            if (mSpent.mCopyBytes >= shares.mCopyBytes)
                return;
            // **A drain whose class lost its room elsewhere is given up**, its slab's free slots open again: arrivals
            // took the room it was chosen against, and a draining slab's own free slots are no class's, so it waited
            // for good. The next drain is chosen against the room that stands.
            if (!mLedger.hasRoom(of))
            {
                mLedger.abandonDrain(*moving);
                mDrainStalled[mLedger.getLayout().placeOf(mLedger.getArena(of))] = true;
                ++mReport.mDrainsAbandoned;
                return;
            }
            const Slot to = reserve(of, mLedger.getOwnerOf(*moving));
            if (owner.mStructure)
            {
                StructureResident& structure = scene.mStructures[MeshIndex(owner.mRow)];
                mOps.push_back(CopyStructure{ .mMesh = MeshIndex(owner.mRow),
                    .mGeneration = structure.mGeneration,
                    .mFrom = *moving,
                    .mTo = placeOf(to),
                    .mBytes = mLedger.getStrideBytes(of),
                    .mKind = StructureCopy::Clone });
                std::visit(
                    [&]<class S>(S& standing) {
                        if constexpr (!std::is_same_v<S, NotStanding> && !std::is_same_v<S, StandingFailed>)
                            standing.mSlot = to;
                    },
                    structure.mStanding);
            }
            else
            {
                TextureResident& texture = scene.mTextures[TextureIndex(owner.mRow)];
                auto* arriving = std::get_if<TextureArriving>(&texture.mStanding);
                TextureStands& stands
                    = arriving != nullptr ? *arriving->mNow : std::get<TextureStands>(texture.mStanding);
                mOps.push_back(StandImage{ .mTexture = TextureIndex(owner.mRow),
                    .mGeneration = texture.mGeneration,
                    .mTo = placeOf(to),
                    .mBytes = mLedger.getStrideBytes(of),
                    .mLevel = stands.mLevel,
                    .mFrom = moving,
                    .mFromLevel = stands.mLevel });
                stands.mSlot = to;
            }
            retireAfter(*moving);
            mSpent.mCopyBytes += mLedger.getStrideBytes(of);
            mReport.mBytesCopied += mLedger.getStrideBytes(of);
        }

        // **What is left to move is another scene's, and waits for that scene's hand-over, which its holder owes it**
        // (`holdsRoom`): the drain is on its way and nothing is asked beside it. **A scene not handed over in
        // `sSceneWaitsMost` frames of the wait is one nobody hands over**: the drain is given up, and no drain takes
        // a slab holding a slot of that scene's until it is handed over again, where a drain left waiting kept every
        // other from starting.
        const std::optional<Slot> left = mLedger.nextToMove();
        if (!left.has_value())
        {
            mDrainWaitsSince.reset();
            return;
        }
        const std::uint8_t other = partsOf(mLedger.getOwnerOf(*left)).mScene;
        mReport.mDrainWaitsOnScene = true;
        if (!mDrainWaitsSince.has_value() || mScenes[other].mHandedAt >= *mDrainWaitsSince)
            mDrainWaitsSince = mTick;
        if (mTick - *mDrainWaitsSince <= sSceneWaitsMost)
            return;
        mLedger.abandonDrain(*left);
        if (std::ranges::find(mUnhanded, ownersOf(other)) == mUnhanded.end())
            mUnhanded.push_back(ownersOf(other));
        mDrainStalled[mLedger.getLayout().placeOf(mLedger.getArena(mLedger.getClassOf(*left)))] = true;
        ++mReport.mDrainsAbandoned;
        mDrainWaitsSince.reset();
    }

    std::size_t Residency::describeBake(const SceneDesc& described, const Scene& scene, const TextureIndex row)
    {
        const TextureRow& table = described.textures().getRows()[row];
        const TextureResident& texture = scene.mTextures[row];
        TextureData bake{ .mSlot = row, .mWrap = table.mWrap, .mEncoding = table.mEncoding };
        if (const TextureIndex from = scene.mTexturePlans[row].mBakedFrom; from != sNoRow)
        {
            bake.mSource = TextureSource::SpriteBake;
            bake.mFrom = from;
            bake.mFormat = TextureFormat::Rgba8Unorm;
        }
        else
        {
            // The layers' diffuse slots the bake reads, the neutral texel a full table gave a layer aside.
            const std::size_t at = mBakeReads.size();
            const Material& chunk = described.materials().getRows()[texture.mGroundOf];
            for (const MaterialLayer& layer : chunk.mLayers.in(described.materials().getLayers()))
                if (layer.mDiffuse != Shaders::TEXTURE_NEUTRAL)
                    mBakeReads.push_back(TextureIndex(layer.mDiffuse));
            mBakeReadsAt.push_back(ReadsAt{ .mBake = mBakes.size(), .mAt = at, .mCount = mBakeReads.size() - at });
            bake.mSource = texture.mShape.mSource;
            bake.mFrom = texture.mGroundOf;
            bake.mFormat = texture.mShape.mFormat;
        }
        bake.mWidth = texture.mShape.mWidth;
        bake.mHeight = texture.mShape.mHeight;
        mBakes.push_back(bake);
        return mBakes.size() - 1;
    }

    void Residency::pointTexels()
    {
        for (const ReadsAt& reads : mBakeReadsAt)
            mBakes[reads.mBake].mReads = std::span<const TextureIndex>(mBakeReads).subspan(reads.mAt, reads.mCount);
        for (const TexelsAt& texels : mTexelsAt)
            std::get<StandImage>(mOps[texels.mOp]).mTexels
                = texels.mBake ? &mBakes[texels.mAt] : &mIssued[texels.mAt].mTexels;
    }

    void Residency::issueArrivals(Scene& scene, const HandOver& handing)
    {
        const Shares& shares = handing.mShares;
        TextureFeed& feed = handing.mFeed;
        const TextureTable& table = handing.mScene.textures();

        // Arrivals and raisings, the most protected first: texels asked of the feed, then stood once they came; a bake
        // once what it is made of stands.
        FeedRoom room = FeedRoom::Open;
        bool slotless = false;
        for (const HoldTier tier : sDemandedTiers)
            for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
            {
                const TexturePlanRow& plan = scene.mTexturePlans[row];
                if (plan.mTier != tier || !plan.mPlanned.has_value())
                    continue;
                const std::uint8_t planned = *plan.mPlanned;
                if (plan.mStanding.has_value() && *plan.mStanding <= planned)
                    continue;
                TextureResident& texture = scene.mTextures[row];
                const std::optional<TextureStands> now = standingOf(texture);
                const ClassIndex of = scene.mClassAt[row][planned];

                // A bake stands whole from what it is made of: a sprite's light from its source at the same level, a
                // composite from its layers. **Each read as it stands after this hand-over's drops**, which come
                // first: a composite's queue saw its layers stand before the hand-over that dropped one, and the bake
                // drew the stand-in it read.
                if (plan.mBakedFrom != sNoRow || texture.mGroundOf != sNoRow)
                {
                    if (plan.mBakedFrom != sNoRow)
                    {
                        const auto* source = std::get_if<TextureStands>(&scene.mTextures[plan.mBakedFrom].mStanding);
                        if (source == nullptr || source->mLevel != planned)
                            continue;
                    }
                    else if (!layersStand(scene.mTexturePlans, handing.mScene, texture.mGroundOf))
                        continue;
                    if (!ensureRoom(of, slotOf(now)))
                        continue;
                    const Slot to = reserve(of, ownerOf(indexOf(scene), false, row.at()));
                    StandImage image{ .mTexture = row,
                        .mGeneration = texture.mGeneration,
                        .mTo = placeOf(to),
                        .mBytes = mLedger.getStrideBytes(of),
                        .mLevel = planned };
                    if (now.has_value())
                    {
                        image.mFrom = now->mSlot;
                        image.mFromLevel = now->mLevel;
                        retireAfter(now->mSlot);
                    }
                    mTexelsAt.push_back(
                        TexelsAt{ .mOp = mOps.size(), .mBake = true, .mAt = describeBake(handing.mScene, scene, row) });
                    mOps.push_back(image);
                    stand(scene, row, TextureStands{ .mLevel = planned, .mSlot = to });
                    continue;
                }

                if (auto* arriving = std::get_if<TextureArriving>(&texture.mStanding))
                {
                    if (!arriving->mMade.has_value() || mSpent.mUploadBytes >= shares.mUploadBytes
                        || !ensureRoom(of, slotOf(now)))
                        continue;
                    const Slot to = reserve(of, ownerOf(indexOf(scene), false, row.at()));
                    StandImage image{ .mTexture = row,
                        .mGeneration = texture.mGeneration,
                        .mTo = placeOf(to),
                        .mBytes = mLedger.getStrideBytes(of),
                        .mLevel = planned };
                    if (now.has_value())
                    {
                        image.mFrom = now->mSlot;
                        image.mFromLevel = now->mLevel;
                        retireAfter(now->mSlot);
                    }
                    FeedMade& made = mIssued.emplace_back(std::move(*arriving->mMade));
                    arriving->mMade.reset();
                    made.mTexels.mSlot = row;
                    made.mTexels.mWrap = table.getRows()[row].mWrap;
                    made.mTexels.mWant = planned;
                    mTexelsAt.push_back(TexelsAt{ .mOp = mOps.size(), .mBake = false, .mAt = mIssued.size() - 1 });
                    mOps.push_back(image);
                    stand(scene, row, TextureStands{ .mLevel = planned, .mSlot = to });
                    mSpent.mUploadBytes += mLedger.getStrideBytes(of);
                    mReport.mBytesUploaded += mLedger.getStrideBytes(of);
                    if (texture.mFinestUploaded.has_value() && planned >= *texture.mFinestUploaded)
                        mReport.mBytesUploadedAgain += mLedger.getStrideBytes(of);
                    texture.mFinestUploaded = std::min(planned, texture.mFinestUploaded.value_or(planned));
                    continue;
                }

                // **Once one is refused for room, the room is closed to those behind it this hand-over**, so it is the
                // first asked once room comes and is never passed for ever by smaller ones; what takes no room goes
                // on. Once the feed has no slot, nothing more goes. A row the feed deferred is passed until its wait
                // ends.
                if (slotless || (texture.mDeferred.has_value() && texture.mDeferred->waitsAt(mTick)))
                    continue;
                const TextureRow& described = table.getRows()[row];
                const FileTexture* const file = std::get_if<FileTexture>(&described.mSource);
                const FeedTicket ticket{ mNextTicket };
                const FeedAdmission admitted = feed.ask(FeedRequest{ .mTicket = ticket,
                                                            .mScene = indexOf(scene),
                                                            .mTexture = row,
                                                            .mGeneration = texture.mGeneration,
                                                            .mFile = file != nullptr ? file->mImage : nullptr,
                                                            .mPartner = file != nullptr ? file->mPartner : nullptr,
                                                            .mEncoding = described.mEncoding,
                                                            .mShape = texture.mShape,
                                                            .mLevel = planned },
                    room);
                if (admitted == FeedAdmission::NoRoom)
                    room = FeedRoom::Closed;
                slotless = admitted == FeedAdmission::NoSlot;
                if (admitted != FeedAdmission::Admitted)
                    continue;
                ++mNextTicket;
                stand(scene, row, TextureArriving{ .mToLevel = planned, .mTicket = ticket, .mNow = now });
            }
    }

    void Residency::issueStructures(Scene& scene, const Shares& shares)
    {
        for (const HoldTier tier : sDemandedTiers)
            for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
            {
                if (const StructurePlanRow& plan = scene.mStructurePlans[row]; plan.mTier != tier || !plan.mPlanned)
                    continue;
                StructureResident& structure = scene.mStructures[row];

                if (std::holds_alternative<NotStanding>(structure.mStanding))
                {
                    if (mSpent.mBuildTriangles >= shares.mBuildTriangles)
                        continue;
                    if (!ensureRoom(structure.mLooseClass, std::nullopt))
                    {
                        // Of what is shown, as the meshes standing nothing they are counted among.
                        if (isShown(tier))
                        {
                            ++mStructuresRoomless;
                            mStructuresRoomlessLarge += mLedger.isLarge(structure.mLooseClass) ? 1u : 0u;
                        }
                        continue;
                    }
                    const Slot loose = reserve(structure.mLooseClass, ownerOf(indexOf(scene), true, row.at()));
                    mOps.push_back(BuildStructure{ .mMesh = row,
                        .mGeneration = structure.mGeneration,
                        .mLoose = placeOf(loose),
                        .mBytes = structure.mLoosePrice.mBytes });
                    stand(scene, row,
                        structure.mShape.mRefits ? StructureStanding(StructureKept{ .mSlot = loose })
                                                 : StructureStanding(StructureLoose{ .mSlot = loose }));
                    mSpent.mBuildTriangles += structure.mShape.mTriangles;
                    mReport.mTrianglesBuilt += structure.mShape.mTriangles;
                    continue;
                }

                // A tight copy where the device answered a smaller size; where it is no smaller, the loose slot is
                // where it stays.
                const auto* loose = std::get_if<StructureLoose>(&structure.mStanding);
                if (loose == nullptr || !loose->mTightBytes.has_value() || mSpent.mTightCopies >= shares.mTightCopies)
                    continue;
                if (mLedger.getStrideBytes(structure.mTightClass) >= mLedger.getStrideBytes(structure.mLooseClass))
                {
                    structure.mTightClass = structure.mLooseClass;
                    stand(scene, row, StructureTight{ .mSlot = loose->mSlot });
                    continue;
                }
                if (!ensureRoom(structure.mTightClass, loose->mSlot))
                    continue;
                const Slot tight = reserve(structure.mTightClass, ownerOf(indexOf(scene), true, row.at()));
                mOps.push_back(CopyStructure{ .mMesh = row,
                    .mGeneration = structure.mGeneration,
                    .mFrom = loose->mSlot,
                    .mTo = placeOf(tight),
                    .mBytes = mLedger.getStrideBytes(structure.mTightClass),
                    .mKind = StructureCopy::Compact });
                retireAfter(loose->mSlot);
                stand(scene, row, StructureTight{ .mSlot = tight });
                ++mSpent.mTightCopies;
                ++mReport.mTightCopies;
            }
    }

    Residency::HandedOver Residency::handOver(const HandOver& handing)
    {
        Scene& scene = sceneOf(handing.mSlot);
        scene.mHandedAt = mTick;
        std::erase(mUnhanded, ownersOf(indexOf(scene)));
        mOps.clear();
        mFreed.clear();
        mReserved.clear();
        mBakes.clear();
        mBakeReads.clear();
        mBakeReadsAt.clear();
        mTexelsAt.clear();
        mRefused.clear();
        mStandingChanges.clear();
        mStructureStandingChanges.clear();
        mDrainStalled.fill(false);
        mStructuresRoomless = 0;
        mStructuresRoomlessLarge = 0;
        for (const OwedDrop& owed : scene.mDropsOwed)
        {
            mOps.push_back(DropImage{ .mTexture = owed.mTexture, .mFrom = owed.mSlot });
            retireAfter(owed.mSlot);
        }
        scene.mDropsOwed.clear();
        syncTextures(scene, handing);
        syncStructures(scene, handing);
        if (mPlanStale)
            plan();

        issueDrops(scene, handing.mFeed);
        issueLowerings(scene, handing.mFeed, handing.mShares);
        issueMoves(scene, handing.mShares);
        issueArrivals(scene, handing);
        issueStructures(scene, handing.mShares);
        pointTexels();

        // What failed since the scene was last handed over, named as its table names it: the tenant that failed, and
        // not one the walk since handed its row.
        for (FailedRow& failed : scene.mFailed)
            if (handing.mScene.textures().isLive(failed.mTexture)
                && handing.mScene.textures().generationOf(failed.mTexture) == failed.mGeneration)
                mRefused.push_back(Refusal{ .mKind = Refused::Texture,
                    .mName = nameOf(handing.mScene.textures().getRows()[failed.mTexture]),
                    .mWhy = std::move(failed.mWhy) });
        scene.mFailed.clear();

        const DeviceEpoch epoch = handing.mDevice.handOver(handing.mSlot, handing.mScene, mOps);
        // **The device has its copy**: what was uploaded goes back to the feed, which destroys it off this thread.
        giveBack(handing.mFeed);
        for (const Slot reserved : mReserved)
            mLedger.commit(reserved);
        for (const Slot freed : mFreed)
            mLedger.retire(freed, epoch);
        mReport.mOpsIssued += static_cast<std::uint32_t>(mOps.size());
        mReport.mSlots = mLedger.count();

        std::uint32_t levelSteps = 0;
        for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
        {
            TextureResident& texture = scene.mTextures[row];
            const TexturePlanRow& plan = scene.mTexturePlans[row];
            const bool live = plan.mKind != PlanRowKind::Empty;
            const bool stands = live && plan.mStanding.has_value();
            if (stands != texture.mStoodReported && live)
                mStandingChanges.push_back(StandingChange{ .mTexture = row, .mStands = stands });
            texture.mStoodReported = stands;
            const std::optional<std::uint8_t> level = live ? plan.mStanding : std::nullopt;
            levelSteps += isShown(plan.mTier) && level.has_value() && texture.mLevelReported.has_value()
                    && *level < *texture.mLevelReported
                ? 1u
                : 0u;
            texture.mLevelReported = level;
        }
        for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
        {
            StructureResident& structure = scene.mStructures[row];
            const StructurePlanRow& plan = scene.mStructurePlans[row];
            const bool live = plan.mKind != PlanRowKind::Empty;
            const bool stands = live && plan.mStands;
            if (stands != structure.mStoodReported && live)
                mStructureStandingChanges.push_back(StructureStandingChange{ .mMesh = row, .mStands = stands });
            structure.mStoodReported = stands;
        }

        MissingResidents missing;
        MissingResidents missingNear;
        std::uint32_t deferred = 0;
        for (const Scene& each : mScenes)
        {
            for (const TextureIndex row : everyRow<TextureIndex>(each.mTextures.size()))
            {
                // **What is shown, and nothing held hidden**: a predicted band's ground and what is asked ahead of a
                // cell (`MaterialsAhead`) stand nothing in nobody's sight, and counted, a crossing waited for them and
                // a frame that drew every texture in view was told as one that drew stand-ins.
                const TexturePlanRow& plan = each.mTexturePlans[row];
                if (!isShown(plan.mTier) || !plan.mPlanned.has_value() || plan.mStanding.has_value())
                    continue;
                const TextureResident& texture = each.mTextures[row];
                if (texture.mDeferred.has_value())
                {
                    ++deferred;
                    continue;
                }
                const auto* const arriving = std::get_if<TextureArriving>(&texture.mStanding);
                const auto why = [&]() -> std::uint32_t MissingResidents::* {
                    if (arriving != nullptr)
                        return arriving->mMade.has_value() ? &MissingResidents::mArrived : &MissingResidents::mAsked;
                    if (plan.mBakedFrom != sNoRow)
                        return each.mTexturePlans[plan.mBakedFrom].mStanding == plan.mPlanned
                            ? &MissingResidents::mUnaskedForRoom
                            : &MissingResidents::mUnaskedBakes;
                    // The layers are told apart in the scene handed over alone, whose description this has.
                    if (texture.mGroundOf != sNoRow)
                        return &each == &scene && layersStand(each.mTexturePlans, handing.mScene, texture.mGroundOf)
                            ? &MissingResidents::mUnaskedForRoom
                            : &MissingResidents::mUnaskedComposites;
                    return &MissingResidents::mUnaskedFiles;
                }();
                ++(missing.*why);
                if (plan.mTier <= HoldTier::Near)
                    ++(missingNear.*why);
            }
            for (const StructurePlanRow& structure : each.mStructurePlans)
            {
                if (!isShown(structure.mTier) || !structure.mPlanned || structure.mStands)
                    continue;
                ++missing.mMeshes;
                if (structure.mTier <= HoldTier::Near)
                    ++missingNear.mMeshes;
            }
        }
        mReport.mLevelSteps += levelSteps;
        missing.mMeshesForRoom = mStructuresRoomless;
        missing.mMeshesForRoomLarge = mStructuresRoomlessLarge;
        mReport.mMissingShown = missing;
        mReport.mMissingNear = missingNear;
        mReport.mDeferredTextures = deferred;
        return HandedOver{
            .mEpoch = epoch, .mRefused = mRefused, .mTextures = mStandingChanges, .mMeshes = mStructureStandingChanges
        };
    }

    void Residency::closeFrame(ResidencyDevice& device)
    {
        assert(mFrameOpen && "a residency frame closed that none opened");
        mFrameOpen = false;
        mBlocks.close(ArenaBlocks::Closing{ .mDevice = device,
            .mLedger = mLedger,
            .mCounts = mPlan.getCounts(),
            .mCapBytes = mReport.mCapBytes,
            .mPinned = OwnerSet{ .mMask = sSceneOfOwner, .mValues = mUnhanded } });
        assert(mLedger.isConsistent() && "the ledger's states and its counts fell apart");
        mTotals.add(mReport);
    }

    bool Residency::movesNext(const Scene& scene) const
    {
        const std::array<std::uint32_t, 1> own{ ownersOf(indexOf(scene)) };
        return mLedger.nextToMove(OwnerSet{ .mMask = sSceneOfOwner, .mValues = own }).has_value();
    }

    bool Residency::holdsRoom(const SceneSlot slot) const
    {
        const Scene* const scene = findScene(slot);
        if (scene == nullptr)
            return false;
        if (movesNext(*scene) || !scene->mDropsOwed.empty())
            return true;
        if (std::ranges::any_of(scene->mTexturePlans, [](const TexturePlanRow& texture) {
                return texture.mStanding.has_value()
                    && (!texture.mPlanned.has_value() || *texture.mPlanned > *texture.mStanding);
            }))
            return true;
        return std::ranges::any_of(scene->mStructurePlans,
            [](const StructurePlanRow& structure) { return structure.mStands && !structure.mPlanned; });
    }

    bool Residency::owes(const SceneSlot slot) const
    {
        const Scene* const scene = findScene(slot);
        if (scene == nullptr)
            return false;
        if (movesNext(*scene))
            return true;
        if (!scene->mDropsOwed.empty() || std::ranges::any_of(scene->mTexturePlans, textureWaits)
            || std::ranges::any_of(scene->mStructurePlans, structureWaits))
            return true;
        return std::ranges::any_of(everyRow<MeshIndex>(scene->mStructures.size()), [&](const MeshIndex row) {
            return structureTightens(scene->mStructures[row], scene->mStructurePlans[row]);
        });
    }

    bool Residency::isSettled(const HoldTier atLeast) const
    {
        for (const Scene& scene : mScenes)
        {
            if (std::ranges::any_of(scene.mTexturePlans,
                    [&](const TexturePlanRow& texture) { return texture.mTier <= atLeast && textureWaits(texture); }))
                return false;
            if (std::ranges::any_of(scene.mStructurePlans, [&](const StructurePlanRow& structure) {
                    return structure.mTier <= atLeast && structureWaits(structure);
                }))
                return false;
        }
        return true;
    }

    bool Residency::standsFrom(const SceneSlot slot, const TextureIndex texture, const std::uint8_t level) const
    {
        const Scene* const scene = findScene(slot);
        if (scene == nullptr || !scene->mTexturePlans.holds(texture))
            return false;
        const std::optional<std::uint8_t> standing = scene->mTexturePlans[texture].mStanding;
        return standing.has_value() && *standing <= level;
    }

    bool Residency::hasFailed(const SceneSlot slot, const TextureIndex texture) const
    {
        const Scene* const scene = findScene(slot);
        return scene != nullptr && scene->mTexturePlans.holds(texture)
            && scene->mTexturePlans[texture].mKind == PlanRowKind::Failed;
    }

    const TextureResident& Residency::getTexture(const SceneSlot slot, const TextureIndex texture) const
    {
        const Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a texture of a scene residency was never told of");
        assert(scene->mTextures.holds(texture) && "a texture residency holds no record of");
        return scene->mTextures[texture];
    }

    const StructureResident& Residency::getStructure(const SceneSlot slot, const MeshIndex mesh) const
    {
        const Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a structure of a scene residency was never told of");
        assert(scene->mStructures.holds(mesh) && "a structure residency holds no record of");
        return scene->mStructures[mesh];
    }

    const TexturePlanRow& Residency::getTexturePlan(const SceneSlot slot, const TextureIndex texture) const
    {
        const Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a texture of a scene residency was never told of");
        assert(scene->mTexturePlans.holds(texture) && "a texture residency holds no record of");
        return scene->mTexturePlans[texture];
    }

    const LevelClasses& Residency::getClasses(const SceneSlot slot, const TextureIndex texture) const
    {
        const Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a texture of a scene residency was never told of");
        assert(scene->mClassAt.holds(texture) && "a texture residency holds no record of");
        return scene->mClassAt[texture];
    }

    const StructurePlanRow& Residency::getStructurePlan(const SceneSlot slot, const MeshIndex mesh) const
    {
        const Scene* const scene = findScene(slot);
        assert(scene != nullptr && "a structure of a scene residency was never told of");
        assert(scene->mStructurePlans.holds(mesh) && "a structure residency holds no record of");
        return scene->mStructurePlans[mesh];
    }
}
