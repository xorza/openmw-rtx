#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <osg/Node>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/rtx/mirror/templates/modelmaterials.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/threads/ownedby.hpp>

namespace ContentStore
{
    class Store;
}

namespace Rtx
{
    class SceneAdopter;
    class SceneDesc;
    class TemplateWalk;
    struct ThreadContent;

    /// **The materials of the models the game preloads, held ahead of the cell that wears them**
    /// (`docs/architecture.md`, "What the game preloads is asked ahead"). A change of cells holds the game until what
    /// the game stands for itself stands (`MWRender::RtxRenderer::standWhole`), and the textures of what a cell's
    /// objects wear were first known as the game inserted them: a crossing into a cell of a hundred and seventy
    /// such files held the handheld's frame 90 to 220 ms for them. The game's preloader loads a cell's models a
    /// second before it predicts the crossing, and tells each as it loaded it.
    ///
    /// **Read where it is told and adopted by the frame**: `read` walks the model's materials on the caller's thread,
    /// the preload worker's, with none of its meshes, and queues them; `collect`, inside the frame's walk, adopts them
    /// through the walk's own resolver and holds each `Hidden`. **One lock over what the two share**, the reader's
    /// held for a lookup and an append and the frame's for the walk's adoptions: a model let go of is unknown to the
    /// reader from that walk on, where a word of it handed over at the next walk lost a telling between the two.
    ///
    /// **Asked at the coarsest footprint, so each texture stands at its floor**: a change of cells waits for what
    /// stands nothing, and a cell's objects arrive a cell away or more, where the floor is near what is read of
    /// them; the walk that places them asks the rest. Asked at the finest, as that walk asks, the models of every
    /// cell the game preloaded were as many textures whole under the handheld's cap as a town wears, and what is
    /// shown stood late for them (`docs/research/2026-12-02-crossing-holds-for-what-the-game-inserts.md`).
    ///
    /// **Every list has its bound**: the models read and not yet adopted, past which one told is dropped and counted;
    /// the materials adopted a walk; the models held, past which those told longest ago are let go of, so nothing
    /// asks the game when a preload ended.
    class MaterialsAhead
    {
    public:
        /// What a model is read under, as the frame's walk reads its clone: the state set every reference of the world
        /// stands under, the walk's mask, and the content store the reading thread reaches.
        struct World
        {
            osg::ref_ptr<const osg::StateSet> mAbove;
            osg::Node::NodeMask mMask = 0;
            ContentStore::Store* mStore = nullptr;

            friend bool operator==(const World&, const World&) = default;
        };

        /// The most models held: what some ten cells' objects come to, a crossing bringing three cells' and the
        /// game's preloader keeping twenty at the most. And the most read and not yet adopted: more of them would be
        /// let go of as they were adopted.
        static constexpr std::size_t sModelsMost = 1024;

        /// The most materials a walk adopts before the next model waits for the next walk: each is a row made and its
        /// textures taken on the frame's thread, and a cell's two hundred are then adopted over six frames of the
        /// second the preloader is ahead.
        static constexpr std::uint32_t sAdoptedAWalkMost = 32;

        MaterialsAhead();
        ~MaterialsAhead();

        MaterialsAhead(const MaterialsAhead&) = delete;
        MaterialsAhead& operator=(const MaterialsAhead&) = delete;

        /// The frame's: what models are read under from here on. Under another than before, every model is let go
        /// of, held or waiting, keyed as it is under a state above that is gone. Until the first, nothing is read.
        void follow(const World& world, SceneDesc& scene);

        /// Any thread but the frame's: reads the materials `model` wears and queues them for the frame. A model
        /// held is told again, which keeps it from being let go of, and one waiting is known. One with no
        /// material, or told while `sModelsMost` wait, is dropped. Every template let go of since the read before
        /// is dropped here.
        void read(const osg::Node& model);

        /// The frame's, inside its walk: adopts what was read, `sAdoptedAWalkMost` materials a walk and the model
        /// that passes it whole, lets go of the models told longest ago past `sModelsMost`, and gives the resolver
        /// back every hold let go of since the walk before.
        void collect(SceneAdopter& into);

        /// The frame's: lets go of every model, held or waiting, and reads nothing until the next `follow`. The
        /// holds the walk's resolver took go back at the next `release`.
        void forget(SceneDesc& scene);

        /// The frame's: gives the resolver back every hold a letting go queued, for a ring no walk collects again.
        void release(SceneAdopter& into);

        /// What it holds and what it dropped, for a report and a test.
        struct Counts
        {
            std::uint32_t mModelsHeld = 0;
            std::uint32_t mMaterialsHeld = 0;
            std::uint32_t mModelsWaiting = 0;
            std::uint32_t mModelsDropped = 0;

            friend bool operator==(const Counts&, const Counts&) = default;
        };
        Counts count() const;

    private:
        /// One material held ahead: the key the resolver holds it under, and the scene's hold and ask on its row,
        /// both empty where the table had no room for it.
        struct HeldMaterial
        {
            const osg::StateSet* mKey = nullptr;
            MaterialHold mHidden;
            MaterialAsk mAsked;
        };

        /// One model held: its template, whose state sets its materials are keyed on, and what they were adopted as.
        /// What was read of it went back for the next read as it was adopted.
        struct HeldModel
        {
            osg::ref_ptr<const osg::Node> mTemplate;
            std::vector<HeldMaterial> mMaterials;
        };

        /// Where a held model stands in `mHeld`, by its template, and when it was last told.
        struct Indexed
        {
            const osg::Node* mModel = nullptr;
            std::uint32_t mSlot = 0;
            std::uint64_t mTold = 0;
        };

        /// Each under `mMutex`.
        std::vector<Indexed>::iterator find(const osg::Node* model);
        std::uint32_t adopt(ModelMaterials&& read, SceneAdopter& into);
        void letGo(std::vector<Indexed>::iterator held, SceneDesc& scene);
        void letGoOfAll(SceneDesc& scene);
        void spare(ModelMaterials&& emptied);

        OwnedBy mOnFrame;

        /// The frame's own: what a letting go owes the resolver.
        std::vector<const osg::StateSet*> mReleasing;

        /// **Under `mMutex`, between the frame and whoever reads**: the world to read under; what was read and waits,
        /// the first told first, and the buffers to read into; the models held, by slot, the slots free, and the
        /// index of the live ones sorted by template, with the scratch a walk picks the longest untold in. **And the
        /// templates let go of, which the next read drops on its own thread**: the last reference to one frees a
        /// model, which is no frame's work.
        mutable std::mutex mMutex;
        std::optional<World> mWorld;
        std::vector<ModelMaterials> mWaiting;
        std::vector<ModelMaterials> mSpare;
        std::vector<osg::ref_ptr<const osg::Node>> mGone;
        std::vector<HeldModel> mHeld;
        std::vector<std::uint32_t> mFreeSlots;
        std::vector<Indexed> mIndex;
        std::vector<Indexed> mOldest;
        std::uint64_t mClock = 0;
        std::uint32_t mMaterialsHeld = 0;
        std::uint32_t mDropped = 0;

        /// One read at a time, and what it reads with, made again where the world moved: the walk is its thread's own
        /// (`TemplateWalk`), and so is the content it asks. And what it took of `mGone` to drop.
        std::mutex mReadMutex;
        std::vector<osg::ref_ptr<const osg::Node>> mDropping;
        std::optional<World> mReadWorld;
        std::unique_ptr<TemplateWalk> mWalk;
        std::unique_ptr<ThreadContent> mContent;
    };
}
