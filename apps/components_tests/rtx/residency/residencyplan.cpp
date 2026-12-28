#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/slotledger.hpp>
#include <components/rtx/residency/residencyplan.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t sKiB = 1024;
        constexpr std::uint64_t sMiB = 1024 * sKiB;
        constexpr std::uint64_t sChunk = 64 * sMiB;
        constexpr ArenaIndex sImages{ 0 };
        constexpr ArenaIndex sBuffers{ 1 };

        SlotLayout layoutOf(const ArenaIndex buffers)
        {
            SlotLayout layout;
            layout.mArenaOf = { sImages, buffers };
            return layout;
        }

        /// A 2048-square chain's levels as a device prices them, a quarter each: a slab a chunk long, one of 16 MiB,
        /// one of 4 MiB, then one of a piece.
        constexpr std::initializer_list<std::uint64_t> sWide{ 5600 * sKiB, 1400 * sKiB, 350 * sKiB, 88 * sKiB,
            22 * sKiB, 6 * sKiB };

        /// A 512-square chain's, a slab of 4 MiB at the first and of a piece from the second.
        constexpr std::initializer_list<std::uint64_t> sNarrow{ 350 * sKiB, 88 * sKiB, 22 * sKiB, 6 * sKiB };

        /// One scene's rows, made by hand, and the plan over them.
        struct Rows
        {
            /// A texture of the levels `bytes` prices, nothing for a level the device holds no image of, wanted at its
            /// finest and floored at `floor`.
            TextureIndex texture(const HoldTier tier, const std::initializer_list<std::uint64_t> bytes,
                const std::uint8_t floor, const std::optional<std::uint8_t> standing = std::nullopt)
            {
                LevelClasses classes;
                classes.fill(sNoRow);
                std::size_t at = 0;
                for (const std::uint64_t each : bytes)
                    classes[at++] = each == 0 ? ClassIndex(sNoRow) : mLedger.classOf(SlotKind::Image, each, 1);
                mClassAt.push_back(classes);
                TexturePlanRow row;
                row.mKind = PlanRowKind::Weighed;
                row.mTier = tier;
                row.mFloor = floor;
                row.mLevels = static_cast<std::uint8_t>(bytes.size());
                row.mStanding = standing;
                mTextures.push_back(row);
                return TextureIndex(static_cast<std::uint32_t>(mTextures.size() - 1));
            }

            MeshIndex structure(const HoldTier tier, const std::uint64_t bytes, const bool stands = false)
            {
                StructurePlanRow row;
                row.mKind = PlanRowKind::Weighed;
                row.mTier = tier;
                row.mStands = stands;
                row.mClass = mLedger.classOf(SlotKind::Buffer, bytes, 1);
                mStructures.push_back(row);
                return MeshIndex(static_cast<std::uint32_t>(mStructures.size() - 1));
            }

            PlanResult run(const std::uint64_t capBytes)
            {
                const PlanScene scene{ .mTextures = RowSpan<TexturePlanRow, TextureIndex>(std::span(mTextures)),
                    .mClassAt = RowSpan<const LevelClasses, TextureIndex>(std::span<const LevelClasses>(mClassAt)),
                    .mStructures = RowSpan<StructurePlanRow, MeshIndex>(std::span(mStructures)) };
                return mPlan.run(mLedger, std::span(&scene, 1), capBytes);
            }

            std::optional<std::uint8_t> plannedOf(const TextureIndex texture) const
            {
                return mTextures[texture.at()].mPlanned;
            }

            SlotLedger mLedger{ layoutOf(sImages) };
            ResidencyPlan mPlan{ mLedger.getLayout() };
            std::vector<TexturePlanRow> mTextures;
            std::vector<LevelClasses> mClassAt;
            std::vector<StructurePlanRow> mStructures;
        };

        constexpr std::optional<std::uint8_t> level(const std::uint8_t at)
        {
            return at;
        }

        /// **What a plan stands in is its slabs' pieces packed sixty-four a chunk and a block a large slot, an
        /// arena at a time, kept as each slot is counted**: seventeen of 256 KiB, eight to a slab of two pieces, are
        /// three slabs, six pieces, and one of 4 KiB one more; nine of a 4 MiB class, eight to a slab of thirty-two
        /// pieces, sixty-four: seventy-one pieces, two chunks, 128 MiB. Two of 16 MiB are large, 32 MiB: 160 MiB of
        /// images, 128 of them in chunks. A thousand 4 KiB buffers, 256 to a piece, are four pieces, a chunk of their
        /// own arena, 224 MiB in all; where one arena holds both kinds, four more pieces of the images' two chunks.
        /// A 4 MiB slot taken back leaves eight to one slab, thirty-nine pieces and one chunk.
        TEST(RtxResidencyPlanTest, countsStandInSlabsPackedIntoChunksAndLargeBlocks)
        {
            for (const ArenaIndex buffers : { sBuffers, sImages })
            {
                SCOPED_TRACE(static_cast<std::uint32_t>(buffers));
                SlotLedger ledger(layoutOf(buffers));
                const ClassIndex quarter = ledger.classOf(SlotKind::Image, 256 * sKiB, 1);
                const ClassIndex tiny = ledger.classOf(SlotKind::Image, 4 * sKiB, 1);
                const ClassIndex eight = ledger.classOf(SlotKind::Image, 4 * sMiB, 1);
                const ClassIndex large = ledger.classOf(SlotKind::Image, 16 * sMiB, 1);
                const ClassIndex buffer = ledger.classOf(SlotKind::Buffer, 4 * sKiB, 1);
                ASSERT_EQ(ledger.getSlotsPerSlab(quarter), 8u);
                ASSERT_EQ(ledger.getSlabPieces(quarter), 2u);
                ASSERT_EQ(ledger.getSlotsPerSlab(eight), 8u);
                ASSERT_EQ(ledger.getSlabPieces(eight), 32u);
                ASSERT_EQ(ledger.getSlotsPerSlab(buffer), 256u);

                PlanCounts counts(ledger.getLayout());
                EXPECT_EQ(counts.total(), 0u);
                const auto add = [&](const ClassIndex of, const std::uint32_t count) {
                    for (std::uint32_t at = 0; at < count; ++at)
                        counts.add(ledger, of);
                };
                add(quarter, 17);
                add(tiny, 1);
                EXPECT_EQ(counts.total(), 64 * sMiB);
                add(eight, 9);
                add(large, 2);
                EXPECT_EQ(counts.total(), 160 * sMiB);
                add(buffer, 1000);
                const bool apart = buffers != sImages;
                EXPECT_EQ(counts.totalIn(sImages), 160 * sMiB);
                EXPECT_EQ(counts.chunkBytesIn(sImages), 128 * sMiB);
                EXPECT_EQ(counts.total(), (apart ? 224 : 160) * sMiB);
                if (apart)
                    EXPECT_EQ(counts.totalIn(sBuffers), 64 * sMiB);
                EXPECT_EQ(counts.countOf(buffer), 1000u);
                EXPECT_EQ(counts.countOf(ClassIndex(99)), 0u) << "a class the plan never held";

                counts.remove(ledger, eight);
                EXPECT_EQ(counts.totalIn(sImages), 96 * sMiB);
                counts.remove(ledger, large);
                EXPECT_EQ(counts.total(), (apart ? 144 : 80) * sMiB);
                counts.clear();
                EXPECT_EQ(counts.total(), 0u);
                EXPECT_EQ(counts.countOf(quarter), 0u);
            }
        }

        /// **A plan that fits gives every want, and one over the cap lowers the least protected first, the most bytes
        /// first, to floors and no further**: a shown wide chain, a hidden one and a hidden narrow one. Under two
        /// chunks each stands at its want, the two wide in one slab a chunk long and the narrow in 4 MiB of another.
        /// Under one, the hidden wide is lowered first, as the most bytes of the lowest tier, down to its floor,
        /// level 5; then the hidden narrow to its own, level 3; and only then the shown one, a level, into a slab of
        /// 16 MiB: all three in one chunk.
        TEST(RtxResidencyPlanTest, aPlanOverTheCapLowersTheLeastProtectedMostBytesFirstToFloors)
        {
            Rows rows;
            const TextureIndex shown = rows.texture(HoldTier::Shown, sWide, 5);
            const TextureIndex hidden = rows.texture(HoldTier::Hidden, sWide, 5);
            const TextureIndex narrow = rows.texture(HoldTier::Hidden, sNarrow, 3);

            EXPECT_EQ(rows.run(4 * sChunk), (PlanResult{ .mPlannedBytes = 2 * sChunk, .mDemandedBytes = 2 * sChunk }));
            EXPECT_EQ(rows.plannedOf(shown), level(0));
            EXPECT_EQ(rows.plannedOf(hidden), level(0));
            EXPECT_EQ(rows.plannedOf(narrow), level(0));

            EXPECT_EQ(
                rows.run(sChunk), (PlanResult{ .mPlannedBytes = sChunk, .mDemandedBytes = sChunk, .mBelowWant = 1 }));
            EXPECT_EQ(rows.plannedOf(shown), level(1));
            EXPECT_EQ(rows.plannedOf(hidden), level(5));
            EXPECT_EQ(rows.plannedOf(narrow), level(3));
        }

        /// **A raise and a lowering are held apart by two watermarks, and only the rows between them are held**: ten
        /// textures of 32, 16 and a quarter mebibytes a level, the first two each a block of its own. A near one
        /// stands a level down; eight hidden ones stand whole; a ninth hidden one stands nothing. Wanted whole they
        /// are 320 MiB.
        ///
        /// Under 300 the plan that fits lowers the first two hidden, 288, and the same lowerings continued a chunk
        /// under, to 236, reach the next four. So the near one rises at once and the arrival stands whole, neither
        /// reached, where every raise waited while the plan stood within a chunk of the cap; the first two come down;
        /// the four between the watermarks stay whole.
        ///
        /// Under 280, less than a chunk lower, a third comes down. Back under 300 it stays down, between its
        /// watermarks, where a plan with one would raise it again. A chunk more, 364, and it rises: the two first
        /// lowered are then the ones between. Under 384 nothing is held.
        TEST(RtxResidencyPlanTest, aRaiseAndALoweringAreHeldApartByTwoWatermarks)
        {
            Rows rows;
            const std::initializer_list<std::uint64_t> blocks{ 32 * sMiB, 16 * sMiB, 256 * sKiB };
            rows.texture(HoldTier::Near, blocks, 2, level(1));
            for (std::uint32_t at = 0; at < 8; ++at)
                rows.texture(HoldTier::Hidden, blocks, 2, level(0));
            rows.texture(HoldTier::Hidden, blocks, 2);

            // The row of each case is the cap in mebibytes and the level each of the ten is given; what is given
            // stands before the next.
            struct Case
            {
                std::uint64_t mCapMiB;
                std::array<std::uint8_t, 10> mLevels;
            };
            constexpr std::array cases{
                Case{ .mCapMiB = 300, .mLevels = { 0, 1, 1, 0, 0, 0, 0, 0, 0, 0 } },
                Case{ .mCapMiB = 280, .mLevels = { 0, 1, 1, 1, 0, 0, 0, 0, 0, 0 } },
                Case{ .mCapMiB = 300, .mLevels = { 0, 1, 1, 1, 0, 0, 0, 0, 0, 0 } },
                Case{ .mCapMiB = 364, .mLevels = { 0, 1, 1, 0, 0, 0, 0, 0, 0, 0 } },
                Case{ .mCapMiB = 384, .mLevels = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },
            };
            for (const Case& each : cases)
            {
                SCOPED_TRACE(each.mCapMiB);
                const PlanResult planned = rows.run(each.mCapMiB * sMiB);
                std::uint64_t bytes = 0;
                for (std::size_t at = 0; at < rows.mTextures.size(); ++at)
                {
                    EXPECT_EQ(rows.mTextures[at].mPlanned, level(each.mLevels[at])) << "texture " << at;
                    bytes += (each.mLevels[at] == 0 ? 32 : 16) * sMiB;
                    rows.mTextures[at].mStanding = rows.mTextures[at].mPlanned;
                }
                EXPECT_EQ(planned, (PlanResult{ .mPlannedBytes = bytes, .mDemandedBytes = bytes }))
                    << "the near one stands whole, and a hidden one lowered is none below its want";
                EXPECT_LE(planned.mPlannedBytes, each.mCapMiB * sMiB);
            }
        }

        /// **A row that stands finer than the plan that fits comes down, and where the rows left between their
        /// watermarks stand in a chunk more than the cap, each takes the level that plan gave it**. A shown wide chain
        /// standing whole beside a hidden narrow one, under a chunk: the plan that fits takes the narrow one to its
        /// floor and the wide one out of its slab a chunk long, a level down, and no watermark holds either finer.
        /// The wide one comes down; the narrow one stays whole, kept as the cache keeps: its slab of 4 MiB stands in
        /// the chunk the plan stands in already.
        ///
        /// A shown wide chain standing two levels down, in 4 MiB, beside a near one standing whole, under a chunk:
        /// the plan that fits stands both whole in one slab a chunk long, and continued it floors both. Left where it
        /// stands, the first would keep 4 MiB of a second chunk beside that slab, two under a cap of one: it rises
        /// to the level the plan that fits gave it.
        TEST(RtxResidencyPlanTest, aPlanSettledBetweenItsWatermarksFitsTheCap)
        {
            Rows down;
            const TextureIndex wide = down.texture(HoldTier::Shown, sWide, 5, level(0));
            const TextureIndex narrow = down.texture(HoldTier::Hidden, sNarrow, 3, level(0));
            EXPECT_EQ(
                down.run(sChunk), (PlanResult{ .mPlannedBytes = sChunk, .mDemandedBytes = sChunk, .mBelowWant = 1 }));
            EXPECT_EQ(down.plannedOf(wide), level(1));
            EXPECT_EQ(down.plannedOf(narrow), level(0));

            Rows up;
            const TextureIndex low = up.texture(HoldTier::Shown, sWide, 5, level(2));
            const TextureIndex whole = up.texture(HoldTier::Near, sWide, 5, level(0));
            EXPECT_EQ(up.run(sChunk), (PlanResult{ .mPlannedBytes = sChunk, .mDemandedBytes = sChunk }));
            EXPECT_EQ(up.plannedOf(low), level(0));
            EXPECT_EQ(up.plannedOf(whole), level(0));
        }

        /// **What fits nowhere is starved and counted, the least protected first**: a near structure in a block of its
        /// own, 16 MiB, and two shown textures in a chunk. Under a cap of nought all three are starved; under 16 MiB
        /// the textures are, at their floors, and the structure stands.
        TEST(RtxResidencyPlanTest, whatFitsNowhereIsStarvedTheLeastProtectedFirst)
        {
            Rows rows;
            const TextureIndex one = rows.texture(HoldTier::Shown, sNarrow, 3);
            const TextureIndex two = rows.texture(HoldTier::Shown, sNarrow, 3);
            const MeshIndex mesh = rows.structure(HoldTier::Near, 16 * sMiB);

            EXPECT_EQ(rows.run(0), (PlanResult{ .mStarvedTextures = 2, .mStarvedStructures = 1 }));
            EXPECT_EQ(rows.plannedOf(one), std::nullopt);
            EXPECT_FALSE(rows.mStructures[mesh.at()].mPlanned);

            EXPECT_EQ(rows.run(16 * sMiB),
                (PlanResult{ .mPlannedBytes = 16 * sMiB, .mDemandedBytes = 16 * sMiB, .mStarvedTextures = 2 }));
            EXPECT_EQ(rows.plannedOf(one), std::nullopt);
            EXPECT_EQ(rows.plannedOf(two), std::nullopt);
            EXPECT_TRUE(rows.mStructures[mesh.at()].mPlanned);
        }

        /// **A bake is planned as one with its source, at the source's level, where the device prices it there**: a
        /// shown source whose levels take a slab of two pieces and one of a piece, and its bake, a slab a chunk long at
        /// the first and one of two pieces at the second. Under two chunks both stand at the first level, a chunk and
        /// two pieces of another. Under one, the unit is lowered a level, three pieces of one chunk: the source below
        /// its want, and the bake at its own. A
        /// bake the device prices no image of at that level is given nothing, and its source stands without it.
        TEST(RtxResidencyPlanTest, aBakeIsPlannedAsOneWithItsSource)
        {
            Rows rows;
            const TextureIndex source = rows.texture(HoldTier::Shown, { 256 * sKiB, 64 * sKiB }, 1);
            const TextureIndex bake = rows.texture(HoldTier::Shown, { 8 * sMiB, 256 * sKiB }, 1);
            rows.mTextures[bake.at()].mBakedFrom = source;
            rows.mTextures[bake.at()].mWanted = 1;

            EXPECT_EQ(rows.run(2 * sChunk), (PlanResult{ .mPlannedBytes = 2 * sChunk, .mDemandedBytes = 2 * sChunk }));
            EXPECT_EQ(rows.plannedOf(source), level(0));
            EXPECT_EQ(rows.plannedOf(bake), level(0));
            EXPECT_EQ(rows.mTextures[source.at()].mBake, bake);

            EXPECT_EQ(
                rows.run(sChunk), (PlanResult{ .mPlannedBytes = sChunk, .mDemandedBytes = sChunk, .mBelowWant = 1 }));
            EXPECT_EQ(rows.plannedOf(source), level(1));
            EXPECT_EQ(rows.plannedOf(bake), level(1));

            rows.mClassAt[bake.at()][0] = sNoRow;
            EXPECT_EQ(rows.run(2 * sChunk), (PlanResult{ .mPlannedBytes = sChunk, .mDemandedBytes = sChunk }));
            EXPECT_EQ(rows.plannedOf(source), level(0));
            EXPECT_EQ(rows.plannedOf(bake), std::nullopt);
        }

        /// **What nothing demands is kept while it fits nine tenths of what the demand leaves, the most lately held
        /// first, else a level coarser, else dropped**: a shown 256 KiB texture, a chunk, and thirty kept ones that
        /// stand whole in blocks of their own, 16 MiB each, their second level 256 KiB. Under five chunks the cache's
        /// share is 64 + 256 × 9/10 = 294.4 MiB, which fourteen blocks fit; the sixteen held longest ago are kept a
        /// level coarser, a slab of the chunk the demand stands in already. One that stands nothing is not kept, nor
        /// one whose tenant went.
        TEST(RtxResidencyPlanTest, theCacheKeepsNineTenthsOfWhatTheDemandLeaves)
        {
            Rows rows;
            rows.texture(HoldTier::Shown, { 256 * sKiB }, 0);
            std::vector<TextureIndex> kept;
            for (std::uint32_t at = 0; at < 30; ++at)
            {
                kept.push_back(rows.texture(HoldTier::Kept, { 16 * sMiB, 256 * sKiB }, 1, level(0)));
                rows.mTextures[kept.back().at()].mLastHeld = 100 + at;
            }
            const TextureIndex unstood = rows.texture(HoldTier::Kept, { 16 * sMiB, 256 * sKiB }, 1);
            const TextureIndex gone = rows.texture(HoldTier::Kept, { 16 * sMiB, 256 * sKiB }, 1, level(0));
            rows.mTextures[gone.at()].mKind = PlanRowKind::Empty;

            EXPECT_EQ(rows.run(5 * sChunk),
                (PlanResult{ .mPlannedBytes = sChunk + 14 * 16 * sMiB, .mDemandedBytes = sChunk }));
            for (std::uint32_t at = 0; at < 30; ++at)
                EXPECT_EQ(rows.plannedOf(kept[at]), level(at < 16 ? 1 : 0)) << at;
            EXPECT_EQ(rows.plannedOf(unstood), std::nullopt);
            EXPECT_EQ(rows.plannedOf(gone), std::nullopt);
        }

        /// **What a demanded texture stands finer than its plan is kept as the cache is, at the level it stands, else
        /// a level coarser, else left at its plan**: a shown 256 KiB anchor, a chunk, and a texture of 32 MiB, 16 MiB
        /// and 256 KiB a level, the first two each a block of its own, that stands whole and wants its third level, in
        /// the anchor's chunk: 64 MiB demanded. Under 100 MiB the cache's share is 64 + 36 × 9/10 = 96.4, which the
        /// block of 32 fits: kept whole. Under 99 it is 95.5: a level coarser, 80. Under 81 it is 79.3: left at its
        /// plan.
        ///
        /// **The most protected first, the most lately held among them, and before what nothing demands**: two of them
        /// under 110, a share of 105.4, which one block of 32 fits and no block of 16 beside it. The one held later is
        /// kept whole; held earlier it is the other; a near one held earliest of all is kept before a shown one; and
        /// a kept one nothing demands, held latest of all, is dropped behind them.
        ///
        /// **Nothing demanded comes down for it**: beside a hidden one that stands nothing and wants its first level,
        /// 96 MiB demanded under 100, the share is 99.6 and the near one is left at its plan.
        ///
        /// **A source is kept as one with its bake**: a bake of the same levels beside its source, 64 MiB a unit at
        /// the first level and 32 at the second. Under 136 the share is 128.8: both whole. Under 135, 127.9: both a
        /// level coarser, 96. Under 99, 95.5, which the source alone would stand a level coarser in: both left at the
        /// plan.
        TEST(RtxResidencyPlanTest, theCacheKeepsWhatADemandedTextureStandsFinerThanItsPlan)
        {
            const std::initializer_list<std::uint64_t> blocks{ 32 * sMiB, 16 * sMiB, 256 * sKiB };
            const auto standsWhole = [&](Rows& rows, const HoldTier tier, const std::uint32_t lastHeld) {
                const TextureIndex texture = rows.texture(tier, blocks, 2, level(0));
                rows.mTextures[texture.at()].mWanted = 2;
                rows.mTextures[texture.at()].mLastHeld = lastHeld;
                return texture;
            };
            struct Case
            {
                std::uint64_t mCapMiB;
                std::uint8_t mLevel;
                std::uint64_t mPlannedMiB;
            };

            {
                Rows rows;
                rows.texture(HoldTier::Shown, { 256 * sKiB }, 0);
                const TextureIndex texture = standsWhole(rows, HoldTier::Shown, 1);
                for (const Case& each : { Case{ 100, 0, 96 }, Case{ 99, 1, 80 }, Case{ 81, 2, 64 } })
                {
                    SCOPED_TRACE(each.mCapMiB);
                    EXPECT_EQ(rows.run(each.mCapMiB * sMiB),
                        (PlanResult{ .mPlannedBytes = each.mPlannedMiB * sMiB, .mDemandedBytes = sChunk }));
                    EXPECT_EQ(rows.plannedOf(texture), level(each.mLevel));
                }
            }

            {
                Rows rows;
                rows.texture(HoldTier::Shown, { 256 * sKiB }, 0);
                const TextureIndex first = standsWhole(rows, HoldTier::Shown, 10);
                const TextureIndex second = standsWhole(rows, HoldTier::Shown, 20);
                const PlanResult oneWhole{ .mPlannedBytes = 96 * sMiB, .mDemandedBytes = sChunk };
                EXPECT_EQ(rows.run(110 * sMiB), oneWhole);
                EXPECT_EQ(rows.plannedOf(first), level(2));
                EXPECT_EQ(rows.plannedOf(second), level(0));

                rows.mTextures[first.at()].mLastHeld = 30;
                EXPECT_EQ(rows.run(110 * sMiB), oneWhole);
                EXPECT_EQ(rows.plannedOf(first), level(0));
                EXPECT_EQ(rows.plannedOf(second), level(2));

                rows.mTextures[first.at()].mLastHeld = 30;
                rows.mTextures[second.at()].mTier = HoldTier::Near;
                rows.mTextures[second.at()].mLastHeld = 5;
                const TextureIndex kept = rows.texture(HoldTier::Kept, blocks, 2, level(0));
                rows.mTextures[kept.at()].mLastHeld = 99;
                EXPECT_EQ(rows.run(110 * sMiB), oneWhole);
                EXPECT_EQ(rows.plannedOf(first), level(2));
                EXPECT_EQ(rows.plannedOf(second), level(0));
                EXPECT_EQ(rows.plannedOf(kept), std::nullopt);
            }

            {
                Rows rows;
                rows.texture(HoldTier::Shown, { 256 * sKiB }, 0);
                const TextureIndex hidden = rows.texture(HoldTier::Hidden, blocks, 2);
                const TextureIndex near = standsWhole(rows, HoldTier::Near, 1);
                EXPECT_EQ(
                    rows.run(100 * sMiB), (PlanResult{ .mPlannedBytes = 96 * sMiB, .mDemandedBytes = 96 * sMiB }));
                EXPECT_EQ(rows.plannedOf(hidden), level(0));
                EXPECT_EQ(rows.plannedOf(near), level(2));
            }

            {
                Rows rows;
                rows.texture(HoldTier::Shown, { 256 * sKiB }, 0);
                const TextureIndex source = standsWhole(rows, HoldTier::Shown, 1);
                const TextureIndex bake = standsWhole(rows, HoldTier::Shown, 1);
                rows.mTextures[bake.at()].mBakedFrom = source;
                for (const Case& each : { Case{ 136, 0, 128 }, Case{ 135, 1, 96 }, Case{ 99, 2, 64 } })
                {
                    SCOPED_TRACE(each.mCapMiB);
                    EXPECT_EQ(rows.run(each.mCapMiB * sMiB),
                        (PlanResult{ .mPlannedBytes = each.mPlannedMiB * sMiB, .mDemandedBytes = sChunk }));
                    EXPECT_EQ(rows.plannedOf(source), level(each.mLevel));
                    EXPECT_EQ(rows.plannedOf(bake), level(each.mLevel));
                }
            }
        }
    }
}
