#include "residencyplan.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <tuple>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t ceilDiv(const std::uint64_t value, const std::uint64_t by)
        {
            return (value + by - 1) / by;
        }

        ClassIndex classAt(const PlanScene& scene, const TextureIndex row, const std::uint8_t level)
        {
            assert(level < scene.mTextures[row].mLevels && "a level past the chain");
            return scene.mClassAt[row][level];
        }

        /// The order a lowering takes its victims in: the least protected, the most bytes first, the lowest scene and
        /// row among equals. A heap's, so a step costs its own lowering.
        constexpr auto sLessLowered = [](const auto& a, const auto& b) {
            return std::tie(a.mTier, a.mKey, b.mScene, b.mRow) < std::tie(b.mTier, b.mKey, a.mScene, a.mRow);
        };
    }

    PlanCounts::PlanCounts(const SlotLayout& layout)
        : mLayout(layout)
    {
    }

    void PlanCounts::clear()
    {
        std::ranges::fill(mCounts, 0u);
        mArenas = {};
        mTotal = 0;
    }

    std::uint64_t PlanCounts::chunkBytesOf(const ArenaTotal& arena) const
    {
        // Slabs of power-of-two runs of pieces fill their chunks with no piece between them.
        return ceilDiv(arena.mSlabPieces, mLayout.piecesPerChunk()) * mLayout.mChunkBytes;
    }

    void PlanCounts::move(
        const SlotLedger& classes, const ClassIndex of, const std::uint32_t was, const std::uint32_t now)
    {
        ArenaTotal& arena = mArenas[mLayout.placeOf(classes.getArena(of))];
        mTotal -= chunkBytesOf(arena) + arena.mLargeBytes;
        if (classes.isLarge(of))
            arena.mLargeBytes = arena.mLargeBytes - was * classes.getStrideBytes(of) + now * classes.getStrideBytes(of);
        else
        {
            const std::uint32_t perSlab = classes.getSlotsPerSlab(of);
            const std::uint64_t pieces = classes.getSlabPieces(of);
            arena.mSlabPieces = arena.mSlabPieces - ceilDiv(was, perSlab) * pieces + ceilDiv(now, perSlab) * pieces;
        }
        mTotal += chunkBytesOf(arena) + arena.mLargeBytes;
    }

    void PlanCounts::add(const SlotLedger& classes, const ClassIndex of)
    {
        if (of.at() >= mCounts.size())
            mCounts.resize(std::size_t{ of.at() } + 1, 0);
        const std::uint32_t was = mCounts[of.at()]++;
        move(classes, of, was, was + 1);
    }

    void PlanCounts::remove(const SlotLedger& classes, const ClassIndex of)
    {
        assert(of.at() < mCounts.size() && "a class's slot taken off a plan that never held one");
        assert(mCounts[of.at()] > 0 && "a class's slot taken off a plan that holds none");
        const std::uint32_t was = mCounts[of.at()]--;
        move(classes, of, was, was - 1);
    }

    std::uint64_t PlanCounts::chunkBytesIn(const ArenaIndex arena) const
    {
        return chunkBytesOf(mArenas[mLayout.placeOf(arena)]);
    }

    std::uint64_t PlanCounts::totalIn(const ArenaIndex arena) const
    {
        return chunkBytesIn(arena) + mArenas[mLayout.placeOf(arena)].mLargeBytes;
    }

    std::uint32_t PlanCounts::countOf(const ClassIndex of) const
    {
        return of.at() < mCounts.size() ? mCounts[of.at()] : 0;
    }

    ResidencyPlan::ResidencyPlan(const SlotLayout& layout)
        : mCounts(layout)
    {
    }

    void ResidencyPlan::addUnit(
        const Planning& planning, const PlanScene& scene, const TextureIndex row, const std::uint8_t level)
    {
        mCounts.add(planning.mClasses, classAt(scene, row, level));
        if (const TextureIndex bake = scene.mTextures[row].mBake; bake != sNoRow)
            if (const ClassIndex of = classAt(scene, bake, level); !of.isNone())
                mCounts.add(planning.mClasses, of);
    }

    void ResidencyPlan::removeUnit(
        const Planning& planning, const PlanScene& scene, const TextureIndex row, const std::uint8_t level)
    {
        mCounts.remove(planning.mClasses, classAt(scene, row, level));
        if (const TextureIndex bake = scene.mTextures[row].mBake; bake != sNoRow)
            if (const ClassIndex of = classAt(scene, bake, level); !of.isNone())
                mCounts.remove(planning.mClasses, of);
    }

    std::uint64_t ResidencyPlan::unitStride(
        const Planning& planning, const PlanScene& scene, const TextureIndex row, const std::uint8_t level)
    {
        std::uint64_t stride = planning.mClasses.getStrideBytes(classAt(scene, row, level));
        if (const TextureIndex bake = scene.mTextures[row].mBake; bake != sNoRow)
            if (const ClassIndex of = classAt(scene, bake, level); !of.isNone())
                stride += planning.mClasses.getStrideBytes(of);
        return stride;
    }

    PlanResult ResidencyPlan::run(
        const SlotLedger& classes, const std::span<const PlanScene> scenes, const std::uint64_t capBytes)
    {
        const Planning planning{ .mClasses = classes, .mScenes = scenes };
        mCounts.clear();
        PlanResult result;

        // 0. **A bake is planned as one with its source**, made from it at its level: a cap that holds the source and
        // not the bake beside it lowers both, where planning the bake after its source left it starved beside a
        // source that would have stood coarser for it.
        for (const PlanScene& scene : scenes)
        {
            for (TexturePlanRow& texture : scene.mTextures)
            {
                texture.mPlanned.reset();
                texture.mBake = sNoRow;
            }
            for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
            {
                const TexturePlanRow& bake = scene.mTextures[row];
                if (bake.mKind != PlanRowKind::Weighed || bake.mBakedFrom == sNoRow || !isDemanded(bake.mTier)
                    || bake.mLevels == 0)
                    continue;
                TexturePlanRow& source = scene.mTextures[bake.mBakedFrom];
                assert(source.mBake == sNoRow && "a file with two bakes");
                assert(bake.mLevels == source.mLevels && "a bake shaped apart from its source");
                source.mBake = row;
            }
        }

        // 1. What is demanded, at what it wants: a texture at its want, or the first level under it the device prices,
        // with its bake; a structure in the class it stands or will stand in.
        for (const PlanScene& scene : scenes)
        {
            for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
            {
                TexturePlanRow& texture = scene.mTextures[row];
                if (texture.mKind != PlanRowKind::Weighed || !isDemanded(texture.mTier) || texture.mBakedFrom != sNoRow
                    || texture.mLevels == 0)
                    continue;
                // A texture demanded and asked by nothing has no distance known for it, and stands whole.
                std::uint8_t level = texture.mWanted.value_or(0);
                while (level < texture.mFloor && classAt(scene, row, level).isNone())
                    ++level;
                texture.mPlanned = level;
                addUnit(planning, scene, row, level);
            }
            for (StructurePlanRow& structure : scene.mStructures)
            {
                structure.mPlanned = structure.mKind == PlanRowKind::Weighed && !structure.mClass.isNone()
                    && isDemanded(structure.mTier);
                if (structure.mPlanned)
                    mCounts.add(classes, structure.mClass);
            }
        }

        // 2. What does not fit is made to, and what still does not is starved.
        const std::uint64_t chunkBytes = classes.getLayout().mChunkBytes;
        mLowering.clear();
        if (mCounts.total() + chunkBytes > capBytes)
            offerLowerings(planning);
        lowerTo(planning, capBytes);
        if (mCounts.total() > capBytes)
            starve(planning, capBytes, result);

        // **A raise and a lowering are held apart by two watermarks** (`docs/architecture.md`, "Residency"): the plan
        // that fits the cap says the level each row must come down to, and the same lowerings continued a chunk under
        // the cap say the level it may rise to. A row that stands stays where it stands between the two, so a cap
        // that moves by less than a chunk raises nothing it then lowers; one that stands nothing takes the first.
        // Only the rows the continuation reached are held, the least protected: the nearest rise at once, where one
        // veto on every raise while the plan stood within a chunk of the cap, which is every plan a lowering made,
        // kept the nearest texture behind the farthest.
        if (mCounts.total() + chunkBytes > capBytes && !mLowering.empty())
            settleBetweenWatermarks(planning, capBytes, capBytes > chunkBytes ? capBytes - chunkBytes : 0);

        // 3. What the demand leaves room for is kept.
        result.mDemandedBytes = mCounts.total();
        keepCache(planning, capBytes);

        // 4. A bake at the level its source is planned at, where the device prices it there.
        for (const PlanScene& scene : scenes)
            for (const TexturePlanRow& source : scene.mTextures)
                if (source.mBake != sNoRow && source.mPlanned.has_value()
                    && !classAt(scene, source.mBake, *source.mPlanned).isNone())
                    scene.mTextures[source.mBake].mPlanned = source.mPlanned;

        result.mPlannedBytes = mCounts.total();
        for (const PlanScene& scene : scenes)
            for (const TexturePlanRow& texture : scene.mTextures)
                if (texture.mPlanned.has_value() && isShown(texture.mTier)
                    && *texture.mPlanned > texture.mWanted.value_or(0))
                    ++result.mBelowWant;
        return result;
    }

    void ResidencyPlan::offerLowering(const Planning& planning, const std::uint8_t sceneAt, const TextureIndex row)
    {
        const PlanScene& scene = planning.mScenes[sceneAt];
        const TexturePlanRow& texture = scene.mTextures[row];
        if (!texture.mPlanned.has_value() || *texture.mPlanned >= texture.mFloor)
            return;
        mLowering.push_back(Weighed{ .mTier = texture.mTier,
            .mKey = unitStride(planning, scene, row, *texture.mPlanned),
            .mScene = sceneAt,
            .mRow = row.at() });
        std::ranges::push_heap(mLowering, sLessLowered);
    }

    void ResidencyPlan::offerLowerings(const Planning& planning)
    {
        for (std::size_t sceneAt = 0; sceneAt < planning.mScenes.size(); ++sceneAt)
            for (const TextureIndex row : everyRow<TextureIndex>(planning.mScenes[sceneAt].mTextures.size()))
                offerLowering(planning, static_cast<std::uint8_t>(sceneAt), row);
    }

    void ResidencyPlan::lowerTo(const Planning& planning, const std::uint64_t limitBytes)
    {
        // Each a level coarser at a time, to its floor and no further.
        while (mCounts.total() > limitBytes && !mLowering.empty())
        {
            std::ranges::pop_heap(mLowering, sLessLowered);
            const Weighed victim = mLowering.back();
            mLowering.pop_back();
            const PlanScene& scene = planning.mScenes[victim.mScene];
            const TextureIndex row(victim.mRow);
            TexturePlanRow& texture = scene.mTextures[row];
            const std::uint8_t from = *texture.mPlanned;
            std::uint8_t to = from + 1;
            while (to < texture.mFloor && classAt(scene, row, to).isNone())
                ++to;
            removeUnit(planning, scene, row, from);
            addUnit(planning, scene, row, to);
            texture.mPlanned = to;
            offerLowering(planning, victim.mScene, row);
        }
    }

    void ResidencyPlan::settleBetweenWatermarks(
        const Planning& planning, const std::uint64_t capBytes, const std::uint64_t raiseBytes)
    {
        mKeep.clear();
        for (const PlanScene& scene : planning.mScenes)
            for (const TexturePlanRow& texture : scene.mTextures)
                mKeep.push_back(texture.mPlanned);
        lowerTo(planning, raiseBytes);

        // Each row to `level`, counted: a bake follows its source afterwards, and a row the plan gives nothing stays.
        const auto give = [&](const PlanScene& scene, const TextureIndex row, const std::uint8_t level) {
            TexturePlanRow& texture = scene.mTextures[row];
            if (*texture.mPlanned == level)
                return;
            removeUnit(planning, scene, row, *texture.mPlanned);
            addUnit(planning, scene, row, level);
            texture.mPlanned = level;
        };
        const auto settle = [&](const bool keepAlone) {
            std::size_t at = 0;
            for (const PlanScene& scene : planning.mScenes)
                for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
                {
                    const std::optional<std::uint8_t> keep = mKeep[at++];
                    const TexturePlanRow& texture = scene.mTextures[row];
                    if (!keep.has_value() || !texture.mPlanned.has_value())
                        continue;
                    const std::optional<std::uint8_t> standing = texture.mStanding;
                    const bool stays = !keepAlone && standing.has_value() && *standing < texture.mLevels
                        && !classAt(scene, row, *standing).isNone();
                    give(scene, row, stays ? std::clamp(*standing, *keep, *texture.mPlanned) : *keep);
                }
        };
        settle(false);
        // Chunks are whole, so rows left between their watermarks may stand in one more than the plan that fits:
        // each then takes the level that plan gave it.
        if (mCounts.total() > capBytes)
            settle(true);
    }

    void ResidencyPlan::starve(const Planning& planning, const std::uint64_t capBytes, PlanResult& result)
    {
        // Whatever floors do not fit is planned at nothing and named, the least protected first, the most bytes first.
        mWeighed.clear();
        for (std::size_t sceneAt = 0; sceneAt < planning.mScenes.size(); ++sceneAt)
        {
            const PlanScene& scene = planning.mScenes[sceneAt];
            const auto at = static_cast<std::uint8_t>(sceneAt);
            for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
                if (const TexturePlanRow& texture = scene.mTextures[row];
                    texture.mPlanned.has_value() && texture.mBakedFrom == sNoRow)
                    mWeighed.push_back(Weighed{ .mTier = texture.mTier,
                        .mKey = unitStride(planning, scene, row, *texture.mPlanned),
                        .mScene = at,
                        .mRow = row.at() });
            for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
                if (const StructurePlanRow& structure = scene.mStructures[row]; structure.mPlanned)
                    mWeighed.push_back(Weighed{ .mTier = structure.mTier,
                        .mKey = planning.mClasses.getStrideBytes(structure.mClass),
                        .mScene = at,
                        .mStructure = true,
                        .mRow = row.at() });
        }
        std::ranges::sort(mWeighed, [](const Weighed& a, const Weighed& b) {
            return std::tie(b.mTier, b.mKey, a.mScene, a.mStructure, a.mRow)
                < std::tie(a.mTier, a.mKey, b.mScene, b.mStructure, b.mRow);
        });
        for (const Weighed& starved : mWeighed)
        {
            if (mCounts.total() <= capBytes)
                break;
            const PlanScene& scene = planning.mScenes[starved.mScene];
            if (starved.mStructure)
            {
                StructurePlanRow& structure = scene.mStructures[MeshIndex(starved.mRow)];
                mCounts.remove(planning.mClasses, structure.mClass);
                structure.mPlanned = false;
                ++result.mStarvedStructures;
                continue;
            }
            const TextureIndex row(starved.mRow);
            TexturePlanRow& texture = scene.mTextures[row];
            removeUnit(planning, scene, row, *texture.mPlanned);
            texture.mPlanned.reset();
            ++result.mStarvedTextures;
            if (texture.mBake != sNoRow)
                ++result.mStarvedTextures;
        }
    }

    void ResidencyPlan::keepCache(const Planning& planning, const std::uint64_t capBytes)
    {
        // What nothing demands, and what a demanded texture stands finer than its plan, is kept while it fits the
        // cache's share of what the demand leaves: the most protected first and the most lately held among them, at
        // the level it stands, else a level coarser, else dropped, or left at its plan. **A want that fell lowers
        // nothing while there is room** (`docs/architecture.md`, "Residency"): the levels come back as a read and an
        // upload, and the room they stood in was nobody's.
        const std::uint64_t demanded = mCounts.total();
        const std::uint64_t limit
            = demanded + (capBytes > demanded ? (capBytes - demanded) * sCacheNumerator / sCacheDenominator : 0);
        mWeighed.clear();
        for (std::size_t sceneAt = 0; sceneAt < planning.mScenes.size(); ++sceneAt)
        {
            const PlanScene& scene = planning.mScenes[sceneAt];
            const auto at = static_cast<std::uint8_t>(sceneAt);
            for (const TextureIndex row : everyRow<TextureIndex>(scene.mTextures.size()))
            {
                const TexturePlanRow& texture = scene.mTextures[row];
                if (texture.mKind == PlanRowKind::Empty || !texture.mStanding.has_value())
                    continue;
                // A bake follows its source.
                if (isDemanded(texture.mTier)
                    && (!texture.mPlanned.has_value() || texture.mBakedFrom != sNoRow
                        || *texture.mStanding >= *texture.mPlanned))
                    continue;
                mWeighed.push_back(
                    Weighed{ .mTier = texture.mTier, .mKey = texture.mLastHeld, .mScene = at, .mRow = row.at() });
            }
            for (const MeshIndex row : everyRow<MeshIndex>(scene.mStructures.size()))
                if (const StructurePlanRow& structure = scene.mStructures[row];
                    structure.mKind != PlanRowKind::Empty && !isDemanded(structure.mTier) && structure.mStands)
                    mWeighed.push_back(Weighed{ .mTier = structure.mTier,
                        .mKey = structure.mLastHeld,
                        .mScene = at,
                        .mStructure = true,
                        .mRow = row.at() });
        }
        std::ranges::sort(mWeighed, [](const Weighed& a, const Weighed& b) {
            return std::tie(a.mTier, b.mKey, a.mScene, a.mStructure, a.mRow)
                < std::tie(b.mTier, a.mKey, b.mScene, b.mStructure, b.mRow);
        });
        for (const Weighed& kept : mWeighed)
        {
            const PlanScene& scene = planning.mScenes[kept.mScene];
            if (kept.mStructure)
            {
                StructurePlanRow& structure = scene.mStructures[MeshIndex(kept.mRow)];
                mCounts.add(planning.mClasses, structure.mClass);
                if (mCounts.total() <= limit)
                    structure.mPlanned = true;
                else
                    mCounts.remove(planning.mClasses, structure.mClass);
                continue;
            }
            const TextureIndex row(kept.mRow);
            TexturePlanRow& texture = scene.mTextures[row];
            const std::uint8_t standing = *texture.mStanding;
            // A demanded row's plan, which it is left at where nothing finer fits; nothing for a row nobody demands.
            const std::optional<std::uint8_t> planned = texture.mPlanned;
            const std::uint8_t coarsest
                = std::min<std::uint8_t>(standing + 1, planned.has_value() ? *planned - 1 : texture.mLevels - 1);
            if (planned.has_value())
                removeUnit(planning, scene, row, *planned);
            texture.mPlanned.reset();
            for (std::uint8_t level = standing; level <= coarsest && !texture.mPlanned.has_value(); ++level)
            {
                if (classAt(scene, row, level).isNone())
                    continue;
                addUnit(planning, scene, row, level);
                if (mCounts.total() <= limit)
                    texture.mPlanned = level;
                else
                    removeUnit(planning, scene, row, level);
            }
            if (!texture.mPlanned.has_value() && planned.has_value())
            {
                addUnit(planning, scene, row, *planned);
                texture.mPlanned = planned;
            }
        }
    }
}
