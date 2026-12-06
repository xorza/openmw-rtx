#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <components/rtx/common/deviceepoch.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/common/rowvector.hpp>
#include <components/rtx/common/slotledger.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/preprocess/texturefeed.hpp>
#include <components/rtx/scene/refusal.hpp>

#include "missingresidents.hpp"
#include "residencyblocks.hpp"
#include "residencydevice.hpp"
#include "residencyop.hpp"
#include "residencyplan.hpp"
#include "slot.hpp"

namespace Rtx
{
    class SceneDesc;
    class TextureTable;

    /// Nothing stands, and nothing is on its way.
    struct NotStanding
    {
        friend bool operator==(const NotStanding&, const NotStanding&) = default;
    };

    /// Content the renderer cannot use: terminal until the row's tenant goes.
    struct StandingFailed
    {
        Refused mCause = Refused::Texture;

        friend bool operator==(const StandingFailed&, const StandingFailed&) = default;
    };

    /// A texture's image standing in a slot, from `mLevel` down.
    struct TextureStands
    {
        std::uint8_t mLevel = 0;
        Slot mSlot;

        friend bool operator==(const TextureStands&, const TextureStands&) = default;
    };

    /// Texels asked of the feed for `mToLevel` and the levels under it to what stands, which keeps standing meanwhile
    /// (`mNow`, none for an arrival); `mMade` once they are in hand, held until the operation that uploads them rides.
    struct TextureArriving
    {
        std::uint8_t mToLevel = 0;
        FeedTicket mTicket{};
        std::optional<TextureStands> mNow{};
        std::optional<FeedMade> mMade{};
    };

    using TextureStanding = std::variant<NotStanding, TextureStands, TextureArriving, StandingFailed>;

    /// A row the feed deferred (`FeedDeferred`), as `ArenaBlocks::Refusal` is a block the device refused: a wait of
    /// one tick of residency's, or of twice the last, `ArenaBlocks::sAskAgainMost` at the most, and the tick it ends
    /// at.
    struct Deferral
    {
        std::uint32_t mPeriod = 1;
        std::uint32_t mAskAt = 0;

        /// The wait after `last`, from `tick`.
        static constexpr Deferral after(const std::optional<Deferral>& last, const std::uint32_t tick)
        {
            const std::uint32_t period = last.has_value() ? std::min(2 * last->mPeriod, ArenaBlocks::sAskAgainMost) : 1;
            return Deferral{ .mPeriod = period, .mAskAt = tick + period };
        }

        /// Whether the wait has not ended at `tick`. By the ticks left, so the tick's wrap is no case: a wait is never
        /// longer than its period.
        constexpr bool waitsAt(const std::uint32_t tick) const
        {
            const std::uint32_t left = mAskAt - tick;
            return left != 0 && left <= mPeriod;
        }

        friend bool operator==(const Deferral&, const Deferral&) = default;
    };

    /// **One texture row's residency, beside the scene's own row, indexed by it**: what stands and what is on its way.
    /// What a plan reads of it is its `TexturePlanRow`, beside it, and nothing here.
    struct TextureResident
    {
        TextureStanding mStanding;

        /// What it stands as: a file's texels as the feed makes them, a sprite's light bake shaped as its source, a
        /// chunk's composite.
        ImageShape mShape;

        /// The tenant of a bake's source row (`TexturePlanRow::mBakedFrom`); a composite's chunk.
        std::uint32_t mBakedFromGeneration = 0;
        MaterialIndex mGroundOf = sNoRow;

        /// The coarser want its readers ask (`TextureTable::getWant`) while it waits to be taken: a want rises at
        /// once and falls only once the coarser one has stood `Residency::sWantHold`, since `mFellAt` on residency's
        /// clock, or at once where the texture neither stands nor has on its way a level finer than it.
        std::optional<std::uint8_t> mFallingTo;
        std::chrono::duration<double> mFellAt{};

        std::uint32_t mGeneration = 0;

        /// The wait the feed's last deferral left, kept until texels come or fail, or the plan gives the row nothing,
        /// so the next is twice it: the row is asked of the feed again once it ends, and stands meanwhile as it
        /// stood.
        std::optional<Deferral> mDeferred{};

        /// The finest level this tenant's texels were uploaded for, nothing before the first: what an upload is held
        /// against to count the bytes that come again (`ResidencyReport::mBytesUploadedAgain`).
        std::optional<std::uint8_t> mFinestUploaded{};

        /// Whether it stood as the last hand-over of its scene ended, which a change of is reported, and at what level.
        bool mStoodReported = false;
        std::optional<std::uint8_t> mLevelReported{};
    };

    /// A structure built loose, its tight size once the device answered it.
    struct StructureLoose
    {
        Slot mSlot;
        std::optional<std::uint64_t> mTightBytes{};

        friend bool operator==(const StructureLoose&, const StructureLoose&) = default;
    };

    /// A structure copied tight.
    struct StructureTight
    {
        Slot mSlot;

        friend bool operator==(const StructureTight&, const StructureTight&) = default;
    };

    /// A structure that refits, which stays as it was built.
    struct StructureKept
    {
        Slot mSlot;

        friend bool operator==(const StructureKept&, const StructureKept&) = default;
    };

    using StructureStanding = std::variant<NotStanding, StructureLoose, StructureTight, StructureKept, StandingFailed>;

    /// One mesh row's structure, beside the scene's own row; what a plan reads of it is its `StructurePlanRow`.
    struct StructureResident
    {
        StructureStanding mStanding;
        StructureShape mShape;

        /// What the device priced its build at, and the classes it stands in loose and, once answered, tight.
        ContentPrice mLoosePrice;
        ClassIndex mLooseClass = sNoRow;
        ClassIndex mTightClass = sNoRow;
        std::uint32_t mGeneration = 0;

        /// Whether it stood as the last hand-over of its scene ended, which a change of is reported.
        bool mStoodReported = false;
    };

    /// What residency came to, for a report and a tour's findings.
    struct ResidencyReport
    {
        /// The cap the plan runs under: the device's, or what the arena held where the device refused a block.
        std::uint64_t mCapBytes = 0;

        /// What the plan stands in, and what of it the demanded tiers take.
        std::uint64_t mPlannedBytes = 0;
        std::uint64_t mDemandedBytes = 0;

        /// What the plan could stand nowhere, of what is demanded: a floor or a structure of `Shown` among it is the
        /// reach shrinking.
        std::uint32_t mStarvedTextures = 0;
        std::uint32_t mStarvedStructures = 0;

        /// Shown textures planned coarser than their want (`PlanResult::mBelowWant`).
        std::uint32_t mBelowWant = 0;

        /// Residents of `HoldTier::Shown` and above the plan gives something that stand nothing yet, by why: what a
        /// frame shows the world without, and a tour's change of cells waits on. What is held hidden is not among it.
        MissingResidents mMissingShown;

        /// Of those, the residents of `HoldTier::Near` and above: what a change of cells waits on but in a tour. The
        /// room's counts (`MissingResidents::mMeshesForRoom`) are the whole's alone.
        MissingResidents mMissingNear;

        /// Shown textures the feed deferred that stand nothing: apart from the missing, so no change of cells waits
        /// for what only the system's memory can bring, and counted, so a frame that drew their stand-in says so.
        std::uint32_t mDeferredTextures = 0;

        /// Textures of `HoldTier::Shown` and above the frame's hand-overs so far raised from a level that stood to a
        /// finer one: each sharpened in view, where it was drawn.
        std::uint32_t mLevelSteps = 0;

        /// The blocks the device refused this frame, which hold the plan to what the arena held until the device is
        /// asked again (`ArenaBlocks`).
        std::uint32_t mBlocksRefused = 0;

        /// The drains this hand-over gave up, their slots' class out of room elsewhere, and whether one waited on
        /// another scene's hand-over for a slot of that scene's.
        std::uint32_t mDrainsAbandoned = 0;
        bool mDrainWaitsOnScene = false;

        /// This frame's work.
        std::uint32_t mOpsIssued = 0;
        std::uint64_t mBytesUploaded = 0;
        std::uint64_t mBytesCopied = 0;
        std::uint32_t mTrianglesBuilt = 0;
        std::uint32_t mTightCopies = 0;

        /// Of `mBytesUploaded`, the uploads for a level as fine as one its texture's tenant was uploaded for before, or
        /// coarser: what a lowering or a drop let go of and a raise brought back, where the rest came for the first
        /// time. A row that lost its tenant and took the same file again counts as new.
        std::uint64_t mBytesUploadedAgain = 0;

        SlotCounts mSlots;
    };

    /// **What residency's frames came to since it was made**, each frame's work added as the frame closes, a frame the
    /// game stood covered for among them (`RtxRenderer::standWhole`), which no measured frame is: the traffic content
    /// asks of the bus to the device and of the device's own memory. Counts that only grow, so two readings' difference
    /// (`since`) is what the frames between them issued.
    struct ResidencyTotals
    {
        std::uint64_t mFrames = 0;
        std::uint64_t mOpsIssued = 0;
        std::uint64_t mBytesUploaded = 0;
        std::uint64_t mBytesUploadedAgain = 0;
        std::uint64_t mBytesCopied = 0;
        std::uint64_t mTrianglesBuilt = 0;
        std::uint64_t mTightCopies = 0;
        std::uint64_t mBlocksRefused = 0;
        std::uint64_t mDrainsAbandoned = 0;

        /// The frames a drain waited on another scene's hand-over (`ResidencyReport::mDrainWaitsOnScene`).
        std::uint64_t mDrainWaitFrames = 0;

        bool operator==(const ResidencyTotals&) const = default;

        constexpr void add(const ResidencyReport& frame)
        {
            ++mFrames;
            mOpsIssued += frame.mOpsIssued;
            mBytesUploaded += frame.mBytesUploaded;
            mBytesUploadedAgain += frame.mBytesUploadedAgain;
            mBytesCopied += frame.mBytesCopied;
            mTrianglesBuilt += frame.mTrianglesBuilt;
            mTightCopies += frame.mTightCopies;
            mBlocksRefused += frame.mBlocksRefused;
            mDrainsAbandoned += frame.mDrainsAbandoned;
            mDrainWaitFrames += frame.mDrainWaitsOnScene ? 1u : 0u;
        }

        constexpr ResidencyTotals since(const ResidencyTotals& earlier) const
        {
            return ResidencyTotals{ .mFrames = mFrames - earlier.mFrames,
                .mOpsIssued = mOpsIssued - earlier.mOpsIssued,
                .mBytesUploaded = mBytesUploaded - earlier.mBytesUploaded,
                .mBytesUploadedAgain = mBytesUploadedAgain - earlier.mBytesUploadedAgain,
                .mBytesCopied = mBytesCopied - earlier.mBytesCopied,
                .mTrianglesBuilt = mTrianglesBuilt - earlier.mTrianglesBuilt,
                .mTightCopies = mTightCopies - earlier.mTightCopies,
                .mBlocksRefused = mBlocksRefused - earlier.mBlocksRefused,
                .mDrainsAbandoned = mDrainsAbandoned - earlier.mDrainsAbandoned,
                .mDrainWaitFrames = mDrainWaitFrames - earlier.mDrainWaitFrames };
        }
    };

    /// **The one owner of what content stands on the device** (`docs/architecture.md`, "Residency"): it turns what
    /// each scene's rows want into a plan that fits the device's cap, by lowering the least protected a level at a
    /// time, and only then issues operations, each with its destination reserved, under a fixed share a frame. Nothing
    /// waits for memory and nothing is refused for room. The shape of Unreal's texture streamer: the plan a pure
    /// function of its inputs, so two processes plan alike. The device and the feed are handed it at each call.
    class Residency
    {
    public:
        /// What one frame issues at most while the game runs: bytes, not milliseconds, so a frame's work is the
        /// content's and not the machine's mood. An operation is issued while any of its share is left.
        struct Shares
        {
            std::uint64_t mUploadBytes = std::uint64_t{ 16 } << 20;
            std::uint64_t mCopyBytes = std::uint64_t{ 8 } << 20;
            std::uint32_t mBuildTriangles = std::uint32_t{ 1 } << 20;
            std::uint32_t mTightCopies = 64;

            /// Every operation a frame: what a settled run pours, which a frame's arrival then never splits.
            static constexpr Shares whole()
            {
                return Shares{ .mUploadBytes = ~std::uint64_t{ 0 },
                    .mCopyBytes = ~std::uint64_t{ 0 },
                    .mBuildTriangles = ~std::uint32_t{ 0 },
                    .mTightCopies = ~std::uint32_t{ 0 } };
            }
        };

        /// What one scene's hand-over is of.
        struct HandOver
        {
            ResidencyDevice& mDevice;
            SceneSlot mSlot;
            const SceneDesc& mScene;
            TextureFeed& mFeed;
            Shares mShares{};
        };

        /// How long a want that fell stands before the plan takes it, in the host's time, so a texture passed by on a
        /// turn of the head is not lowered and raised again.
        static constexpr std::chrono::milliseconds sWantHold{ 500 };

        /// The longer side of a texture's floor.
        static constexpr std::uint32_t sFloorSide = 64;

        /// How many scenes stand at once: the world and the pictures inside the interface.
        static constexpr std::size_t sScenesMost = 64;

        /// @param device read for its arenas, as the layout is made.
        Residency(const ResidencyDevice& device, const SlotLayout& layout);

        Residency(const Residency&) = delete;
        Residency& operator=(const Residency&) = delete;
        ~Residency() = default;

        void addScene(SceneSlot slot);

        /// **The device let the scene's slot go or builds it anew** (`SceneHolder::dropViewScene`, `standScene`): every
        /// image of the scene goes with it, so its residents are forgotten and their slots retire as the device's own
        /// burials do (`ResidencyDevice::retireEpoch`), with nothing handed over.
        void forgetScene(SceneSlot slot, TextureFeed& feed, const ResidencyDevice& device);

        /// Whether residency holds a scene in `slot`.
        bool holds(SceneSlot slot) const { return findScene(slot) != nullptr; }

        /// Once a frame, before any scene is handed over: what the device finished and found, its cap, and what the
        /// feed made.
        ///
        /// Never inside another frame: the frame before is closed first.
        ///
        /// @param sinceLast the frame's step on the host's clock: the wall's in play, the stated step in a measured
        ///        run, and nought while a stop holds the clock, so a want that fell is not taken under a cover.
        void openFrame(ResidencyDevice& device, TextureFeed& feed, std::chrono::duration<double> sinceLast);

        /// A texture that began or stopped standing in a hand-over, which the scene's owner tells its table
        /// (`SceneDesc::standTexture`): what lets a file rest.
        struct StandingChange
        {
            TextureIndex mTexture = sNoRow;
            bool mStands = false;
        };

        /// A mesh's structure that began or stopped standing in a hand-over (`SceneDesc::standMesh`): what lets a
        /// static mesh rest.
        struct StructureStandingChange
        {
            MeshIndex mMesh = sNoRow;
            bool mStands = false;
        };

        /// **What one hand-over yielded**, the scene's owner's to act on at once: each span stands until the next
        /// hand-over of any scene.
        struct HandedOver
        {
            /// The epoch the scene's operations ride.
            DeviceEpoch mEpoch;

            /// What it found the renderer cannot use, to report with the rest of what content was refused
            /// (`SceneDesc::refusals`).
            std::span<const Refusal> mRefused;

            std::span<const StandingChange> mTextures;
            std::span<const StructureStandingChange> mMeshes;
        };

        /// Takes in what moved in the scene's rows, plans where an input moved, and hands the device the scene's
        /// operations under what is left of the frame's shares.
        [[nodiscard]] HandedOver handOver(const HandOver& handing);

        /// Once a frame, after the last hand-over: blocks asked and given back.
        void closeFrame(ResidencyDevice& device);

        /// **The most frames a drain waits on a scene not handed over since the wait began**: its holder hands it
        /// over within the frame it holds room up (`holdsRoom`). Past it the scene is taken for one nobody hands
        /// over: the drain is given up, room is asked as though nothing drained, and that scene's slots are no
        /// drain's until it is handed over again.
        static constexpr std::uint32_t sSceneWaitsMost = 8;

        /// Whether a scene has operations queued, so its owner hands it over though nothing in it moved.
        bool owes(SceneSlot slot) const;

        /// Whether the scene's hand-over is what others wait on: a drain has a slot of its own to move, a drop of
        /// its own is owed, or it stands what the plan lowers or no longer gives. **Whoever holds a scene hands it
        /// over while this holds, drawn or not, on every frame that hands the world over**, a frame that only
        /// covers among them: a drain takes a slab whoever owns its slots (`SlotLedger::drainFor`), and a picture's
        /// scene, handed over only as its picture was redrawn, held a slot in eleven chunks of the handheld's arena
        /// through a whole flight.
        bool holdsRoom(SceneSlot slot) const;

        /// Whether nothing is queued or on its way for a resident of `atLeast` or a more protected tier.
        bool isSettled(HoldTier atLeast) const;

        /// Whether `texture` stands from `level` or finer: what a composite asks of its layers.
        bool standsFrom(SceneSlot slot, TextureIndex texture, std::uint8_t level) const;

        /// Whether `texture`'s texels failed, so that it stands nothing and never will.
        bool hasFailed(SceneSlot slot, TextureIndex texture) const;

        const ResidencyReport& getReport() const { return mReport; }

        /// Every frame closed so far, added up.
        const ResidencyTotals& getTotals() const { return mTotals; }

        const TextureResident& getTexture(SceneSlot slot, TextureIndex texture) const;
        const TexturePlanRow& getTexturePlan(SceneSlot slot, TextureIndex texture) const;
        const LevelClasses& getClasses(SceneSlot slot, TextureIndex texture) const;
        const StructureResident& getStructure(SceneSlot slot, MeshIndex mesh) const;
        const StructurePlanRow& getStructurePlan(SceneSlot slot, MeshIndex mesh) const;
        const SlotLedger& getLedger() const { return mLedger; }

    private:
        /// What stood of a texture whose texels failed, given back by its scene's next hand-over.
        struct OwedDrop
        {
            TextureIndex mTexture = sNoRow;
            Slot mSlot;
        };

        /// A texture that failed, by its row and the tenant that failed: the walk between a frame's opening and its
        /// hand-over may free the row and hand it to another file, which the failure is not of.
        struct FailedRow
        {
            TextureIndex mTexture = sNoRow;
            std::uint32_t mGeneration = 0;
            std::string mWhy;
        };

        /// One scene's rows: each texture's resident, the row the plan reads of it and its classes, one beside the
        /// other at the scene's own index, and each mesh's likewise.
        struct Scene
        {
            SceneSlot mSlot;
            RowVector<TextureResident, TextureIndex> mTextures{};
            RowVector<TexturePlanRow, TextureIndex> mTexturePlans{};
            RowVector<LevelClasses, TextureIndex> mClassAt{};
            RowVector<StructureResident, MeshIndex> mStructures{};
            RowVector<StructurePlanRow, MeshIndex> mStructurePlans{};

            /// A dropped scene's entry stands empty until a scene takes it again, so a scene's place, which a slot's
            /// owner names, never moves.
            bool mActive = false;

            /// The frame it was last handed over on, by residency's count of frames opened.
            std::uint32_t mHandedAt = 0;
            std::vector<OwedDrop> mDropsOwed{};

            /// What failed since the scene was last handed over, and why: named as a refusal by the next hand-over,
            /// which holds the scene's table.
            std::vector<FailedRow> mFailed{};
        };

        Scene& sceneOf(SceneSlot slot);
        Scene* findScene(SceneSlot slot);
        const Scene* findScene(SceneSlot slot) const;
        std::uint8_t indexOf(const Scene& scene) const;

        void syncTextures(Scene& scene, const HandOver& handing);

        /// Takes the level a row's readers ask as its want, nothing where nothing asks: at once where it rose, where
        /// it is none or follows none, and where it fell and lowers nothing the texture stands or has on its way,
        /// else once the fall has stood `sWantHold`.
        void takeWant(TextureResident& texture, TexturePlanRow& plan, std::optional<std::uint8_t> want);
        void syncStructures(Scene& scene, const HandOver& handing);
        void resetTexture(Scene& scene, TextureIndex row, TextureFeed& feed);
        void resetStructure(Scene& scene, MeshIndex row);
        void plan();

        /// **What stands of a row changes here alone**, so the row the plan reads says what the resident says: the
        /// level that stands and whether the content failed, a structure's standing and the class it stands in.
        void stand(Scene& scene, TextureIndex row, TextureStanding standing);
        static void stand(Scene& scene, MeshIndex row, StructureStanding standing);

        /// Keeps the texels `texture` waits with, where they came, for the feed to have back: what the standing that
        /// replaces it would destroy where it stands.
        void keepMade(TextureResident& texture);

        /// Gives the feed back every completion this is done with (`TextureFeed::giveBack`).
        void giveBack(TextureFeed& feed);

        /// Whether each row the plan reads says what its resident says: what a debug build holds `stand` and
        /// `shapeTexture` to before each plan.
        static bool mirrors(const Scene& scene);

        /// Whether an operation that takes a slot of `of` and gives up `leaving` once it ran, none for one that only
        /// takes, may be issued now: `of` has a slot, and where it has none, a drain is asked where no block can come,
        /// and where nothing drains, the transit chunk. **What the operation is to the arena's memory is read off the
        /// two**, one that leaves a larger slot than it takes giving memory back (`ArenaBlocks::RoomUse`). **Never
        /// where this hand-over reserved `leaving`**: what it wrote, none of its operations gives back.
        bool ensureRoom(ClassIndex of, std::optional<Slot> leaving);

        /// Whether a drain has a slot of `scene`'s to move.
        bool movesNext(const Scene& scene) const;

        void issueDrops(Scene& scene, TextureFeed& feed);
        void issueLowerings(Scene& scene, TextureFeed& feed, const Shares& shares);
        void issueMoves(Scene& scene, const Shares& shares);
        void issueArrivals(Scene& scene, const HandOver& handing);
        void issueStructures(Scene& scene, const Shares& shares);

        /// A slot of `of` for `owner`, reserved until the hand-over being issued returned: committed only then, so no
        /// drain chosen meanwhile empties the slab it stands in and nothing issued reads what it is yet to hold.
        [[nodiscard]] Slot reserve(ClassIndex of, SlotOwner owner);

        /// A slot given back by this hand-over, retired at the epoch it rides.
        void retireAfter(Slot slot);

        static SlotOwner ownerOf(std::uint8_t scene, bool structure, std::uint32_t row);

        /// Gives a texture its shape: prices every level of it, and finds its floor.
        void shapeTexture(Scene& scene, TextureIndex row, const ImageShape& shape, const ResidencyDevice& device);

        /// Where `slot` stands, as an operation names its destination.
        SlotPlace placeOf(Slot slot) const;

        /// The shape a live row stands as; where it stands as nothing, the row failed and why, as a refusal says it.
        std::optional<std::string> describeShape(
            Scene& scene, const TextureTable& table, TextureIndex row, const ResidencyDevice& device);

        /// A bake's or a composite's description, kept for this hand-over's operation.
        std::size_t describeBake(const SceneDesc& described, const Scene& scene, TextureIndex row);

        /// Points each issued `StandImage` at what it uploads or bakes from.
        void pointTexels();

        SlotLedger mLedger;
        std::vector<Scene> mScenes;
        DeviceEvents mEvents;
        ResidencyPlan mPlan;
        ArenaBlocks mBlocks;

        /// The scenes' rows as the plan is handed them, kept so a plan allocates nothing.
        std::vector<PlanScene> mPlanScenes;

        /// The arenas whose drain this hand-over's moves could not go on with: a slot of a scene nobody hands over,
        /// or one whose class had no room left (`issueMoves`). By the arena's place (`SlotLayout::placeOf`).
        std::array<bool, sSlotKindCount> mDrainStalled{};

        /// The frame a drain was first left with a slot of a scene not handed over since (`issueMoves`), nothing
        /// where none waits.
        std::optional<std::uint32_t> mDrainWaitsSince;

        /// The scenes a drain waited on past `sSceneWaitsMost`, by the bits their slots' owners carry: no drain takes a
        /// slab holding a slot of one until that scene is handed over again, or goes.
        std::vector<std::uint32_t> mUnhanded;

        /// The shown structures this hand-over's issue found no room for, and of those the ones of a large class.
        std::uint32_t mStructuresRoomless = 0;
        std::uint32_t mStructuresRoomlessLarge = 0;
        bool mPlanStale = true;
        std::uint32_t mNextTicket = 0;

        /// **Two counters for two questions.** The frames' steps summed: what a fallen want is held against, a length
        /// of time a held clock rightly stops. And one a frame opened: what the cache orders every scene's rows by
        /// (`TexturePlanRow::mLastHeld`), which must never tie two frames and was each scene's own count of hand-overs,
        /// so a picture's resting content always ranked behind the world's.
        std::chrono::duration<double> mClock{};
        std::uint32_t mTick = 0;

        /// Whether a frame is open, between `openFrame` and `closeFrame`: one at a time, since the report an open
        /// zeroes is the one the close adds to the totals.
        bool mFrameOpen = false;

        /// What this frame has spent of its share, and what this hand-over issues and gives back.
        Shares mSpent;
        std::vector<ResidencyOp> mOps;
        std::vector<Slot> mFreed;
        std::vector<Slot> mReserved;

        /// The tier each texture of the scene being synced is held at as a waiting composite's layer, `Unheld` for
        /// none (`syncTextures`): kept, so a sync allocates nothing.
        std::vector<HoldTier> mLayerTiers;

        /// What this hand-over's operations upload or bake from, which each `StandImage` points into once every
        /// operation is issued (`TexelsAt`): the feed's texels, and the bakes' descriptions and the composites' layers.
        struct TexelsAt
        {
            std::size_t mOp = 0;
            bool mBake = false;
            std::size_t mAt = 0;
        };
        std::vector<FeedMade> mIssued;

        /// The completions done with since the feed was last at hand: a tenant's that left, a plan's that moved.
        std::vector<FeedMade> mDoneWith;
        std::vector<TextureData> mBakes;
        struct ReadsAt
        {
            std::size_t mBake = 0;
            std::size_t mAt = 0;
            std::size_t mCount = 0;
        };
        std::vector<ReadsAt> mBakeReadsAt;
        std::vector<TextureIndex> mBakeReads;
        std::vector<TexelsAt> mTexelsAt;
        std::vector<Refusal> mRefused;
        std::vector<StandingChange> mStandingChanges;
        std::vector<StructureStandingChange> mStructureStandingChanges;

        ResidencyReport mReport;
        ResidencyTotals mTotals;
    };
}
