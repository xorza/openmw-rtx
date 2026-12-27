#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/slotledger.hpp>
#include <components/rtx/image/texturedata.hpp>

namespace Rtx
{
    /// What a row is to the plan.
    enum class PlanRowKind : std::uint8_t
    {
        /// No tenant.
        Empty,

        /// A tenant the plan weighs wherever it has something to stand in: a chain of levels, a class.
        Weighed,

        /// Content the renderer cannot use, which the plan gives nothing until its tenant goes.
        Failed,
    };

    /// **What the plan reads and answers of one texture**: the two dozen bytes of a resident a plan walks, apart from
    /// its standing, its shape and what is on its way, so a plan over a worldspace's textures stays in the cache.
    struct TexturePlanRow
    {
        PlanRowKind mKind = PlanRowKind::Empty;
        HoldTier mTier = HoldTier::Unheld;

        /// The level its readers ask, as residency holds it: risen at once, fallen only once it stood. Nothing where
        /// nothing asks, which a plan stands whole where the row is demanded.
        std::optional<std::uint8_t> mWanted;

        /// The first level whose longer side is `Residency::sFloorSide` texels or fewer: what a texture that stands at
        /// all stands, and what a lowering stops at.
        std::uint8_t mFloor = 0;

        /// How many levels its chain has: none until it is shaped.
        std::uint8_t mLevels = 0;

        /// The level that stands, nothing where none does.
        std::optional<std::uint8_t> mStanding;

        /// What the plan gives it, nothing where it drops it: written by each plan.
        std::optional<std::uint8_t> mPlanned;

        /// The frame a hold last stood on it that asked a level no coarser than it stands, by residency's count of
        /// frames opened, one for every scene: every hold of a row nothing demands, and a demanded row's while its
        /// want reaches what stands. What the cache keeps the most lately held by.
        std::uint32_t mLastHeld = 0;

        /// A bake's source row, which the bake follows a level at a time: none for a file and a composite.
        TextureIndex mBakedFrom = sNoRow;

        /// The demanded bake made from it, which the plan counts, lowers and starves with it as one: written by each
        /// plan.
        TextureIndex mBake = sNoRow;
    };

    static_assert(sizeof(TexturePlanRow) <= 24, "a plan's row grown past what its walk was sized for");

    /// What the plan reads and answers of one mesh's structure.
    struct StructurePlanRow
    {
        PlanRowKind mKind = PlanRowKind::Empty;
        HoldTier mTier = HoldTier::Unheld;
        bool mStands = false;

        /// Whether the plan gives it a slot: written by each plan.
        bool mPlanned = false;

        /// The class it stands in or will: none for a mesh of no triangle, which stands nothing.
        ClassIndex mClass = sNoRow;
        std::uint32_t mLastHeld = 0;
    };

    /// The class each level of a texture stands in, from the finest down; none where the device prices no image of it.
    using LevelClasses = std::array<ClassIndex, sChainLevelsMost>;

    /// One scene's rows, as the plan is handed them.
    struct PlanScene
    {
        RowSpan<TexturePlanRow, TextureIndex> mTextures;
        RowSpan<const LevelClasses, TextureIndex> mClassAt;
        RowSpan<StructurePlanRow, MeshIndex> mStructures;
    };

    /// What a plan came to.
    struct PlanResult
    {
        /// What the plan stands in, and what of it the demanded tiers take.
        std::uint64_t mPlannedBytes = 0;
        std::uint64_t mDemandedBytes = 0;

        /// What the plan could stand nowhere, of what is demanded.
        std::uint32_t mStarvedTextures = 0;
        std::uint32_t mStarvedStructures = 0;

        /// Shown textures planned coarser than their want: what a frame draws coarser than it asks. A hidden one
        /// lowered is the plan lowering the least protected first, and no fault of the picture.
        std::uint32_t mBelowWant = 0;

        friend bool operator==(const PlanResult&, const PlanResult&) = default;
    };

    /// The slots a plan stands in, a count a class, with what they come to in whole chunks and blocks kept as they
    /// move, so a step of the plan is a constant's work.
    class PlanCounts
    {
    public:
        explicit PlanCounts(const SlotLayout& layout);

        void clear();

        /// One slot more or fewer of `of`, a class of `classes`.
        void add(const SlotLedger& classes, ClassIndex of);
        void remove(const SlotLedger& classes, ClassIndex of);

        /// What every arena's slots stand in: the slabs each class needs, packed into chunks, and a block a large
        /// slot.
        std::uint64_t total() const { return mTotal; }
        std::uint64_t totalIn(ArenaIndex arena) const;

        /// What of `totalIn` stands in chunks.
        std::uint64_t chunkBytesIn(ArenaIndex arena) const;
        std::uint32_t countOf(ClassIndex of) const;

    private:
        struct ArenaTotal
        {
            /// The pieces its classes' slabs take, and the bytes of its large slots' blocks.
            std::uint64_t mSlabPieces = 0;
            std::uint64_t mLargeBytes = 0;
        };

        std::uint64_t chunkBytesOf(const ArenaTotal& arena) const;
        void move(const SlotLedger& classes, ClassIndex of, std::uint32_t was, std::uint32_t now);

        SlotLayout mLayout;
        std::vector<std::uint32_t> mCounts;
        std::array<ArenaTotal, sSlotKindCount> mArenas{};
        std::uint64_t mTotal = 0;
    };

    /// **The plan**: which level of each texture and which structures stand, a function of its rows, the cap and the
    /// ledger's classes, with no device, feed or scene (`docs/architecture.md`, "Residency"). An object, so its counts
    /// and its scratch are kept between plans and a plan allocates nothing once warm.
    class ResidencyPlan
    {
    public:
        /// The share of what the demand leaves that the cache keeps in: what nothing demands, and what a demanded
        /// texture stands finer than its plan.
        static constexpr std::uint64_t sCacheNumerator = 9;
        static constexpr std::uint64_t sCacheDenominator = 10;

        explicit ResidencyPlan(const SlotLayout& layout);

        /// Plans every row of `scenes` under `capBytes`, writing each row's answer, in classes of `classes`.
        PlanResult run(const SlotLedger& classes, std::span<const PlanScene> scenes, std::uint64_t capBytes);

        /// What the last plan stands in.
        const PlanCounts& getCounts() const { return mCounts; }

    private:
        /// A row the plan weighs, by what it protects and costs: a lowering's victim, a starved row, a kept one.
        struct Weighed
        {
            HoldTier mTier = HoldTier::Unheld;
            std::uint64_t mKey = 0;
            std::uint8_t mScene = 0;
            bool mStructure = false;
            std::uint32_t mRow = 0;
        };

        /// What the plan's steps are handed.
        struct Planning
        {
            const SlotLedger& mClasses;
            std::span<const PlanScene> mScenes;
        };

        /// What a texture and its bake (`TexturePlanRow::mBake`) take at `level`, counted or taken back as one; the
        /// bake's part only where the device prices its level. A unit's stride is what a lowering weighs it by.
        void addUnit(const Planning& planning, const PlanScene& scene, TextureIndex row, std::uint8_t level);
        void removeUnit(const Planning& planning, const PlanScene& scene, TextureIndex row, std::uint8_t level);
        static std::uint64_t unitStride(
            const Planning& planning, const PlanScene& scene, TextureIndex row, std::uint8_t level);

        /// Puts a row that stands above its floor among the lowerings' victims, each row of every scene.
        void offerLowering(const Planning& planning, std::uint8_t sceneAt, TextureIndex row);
        void offerLowerings(const Planning& planning);

        /// Lowers the victims in their order until the plan stands in `limitBytes` or none is left above its floor.
        void lowerTo(const Planning& planning, std::uint64_t limitBytes);

        /// Continues the lowerings to `raiseBytes` and gives each row its level between the two plans.
        void settleBetweenWatermarks(const Planning& planning, std::uint64_t capBytes, std::uint64_t raiseBytes);
        void starve(const Planning& planning, std::uint64_t capBytes, PlanResult& result);
        void keepCache(const Planning& planning, std::uint64_t capBytes);

        PlanCounts mCounts;

        /// The lowerings' victims, a heap, kept from the plan that fits the cap to the one a chunk under it.
        std::vector<Weighed> mLowering;

        /// Each texture's level in the plan that fits the cap, scene after scene, while the lowerings continue.
        std::vector<std::optional<std::uint8_t>> mKeep;
        std::vector<Weighed> mWeighed;
    };
}
