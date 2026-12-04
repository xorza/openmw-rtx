#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include <osg/Callback>
#include <osg/Node>
#include <osg/Texture2D>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/rtx/common/classanswers.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/common/rowvector.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/common/slots.hpp>
#include <components/rtx/common/steadymap.hpp>
#include <components/rtx/image/imagefacts.hpp>
#include <components/rtx/image/specularlayout.hpp>
#include <components/rtx/image/texels.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/sceneutil/statesetupdater.hpp>

#include "mirroridentity.hpp"
#include "mirrorpass.hpp"
#include "surfacedescription.hpp"

namespace osg
{
    class Image;
    class NodeVisitor;
    class StateSet;
}

namespace Rtx
{
    struct ThreadContent;
    class SceneDesc;
    struct Shading;

    /// What a chain of state sets says a surface is, read where the chain is and adopted where the
    /// scene is. Everything here points into the state sets it was read from, so a reading is good
    /// for as long as the model that carries them stands. **No key**: the frame keys a reading as
    /// it adopts it, off the chain `chainOf` kept beside it, with the walk's own `ChainKeys`.
    struct MaterialReading
    {
        /// What the content said, or nothing where nothing did.
        std::optional<SurfaceDescription> mDescribed{};

        /// What the diffuse map's texels say — asked by the reader for the surfaces the answer
        /// changes, a blended one, and left unset for every other, so the frame asks nothing of it.
        std::optional<ImageFacts> mDiffuseFacts{};

        /// What the normal map's texels say, for a surface whose normal map's alpha is a height: the
        /// heights its relief spans.
        std::optional<ImageFacts> mNormalFacts{};

        /// What the `_spec` map's texels say, for a surface that wears one: what its channels mean
        /// (`SpecularLayout`), which binds the surface's maps.
        std::optional<ImageFacts> mSpecularFacts{};

        /// Whether the reader laid upstream's groundcover override over `mDescribed`
        /// (`CellReader::readModel`), which no state set of the chain states: the frame keys it
        /// apart, since the same chain read as a static wears another material.
        bool mGroundcover = false;
    };

    /// Turns what the content says a surface is into the scene's materials, and keeps the textures
    /// they name. Keyed on the chain of state sets that state anything (`ChainKeys`); a controller
    /// rewriting one is the exception, and `resolve` reads that one again on every frame. The
    /// animation is here because OpenMW animates shading with a state set that belongs to the
    /// traversal rather than to the graph, so a walk has to build it.
    class MaterialResolver
    {
    public:
        /// A material slot and the key it is held under (`Shading::materialKey`).
        struct Resolved
        {
            MaterialIndex mIndex = sNoRow;
            const osg::StateSet* mKey = nullptr;
        };

        /// What `animate` answers for a node: the state set its controllers wrote this frame, null where none writes
        /// one, and the flipbooks among those controllers, a run of this resolver's that the link made of the state
        /// set carries (`Shading::mFlipbooks`).
        struct Animation
        {
            const osg::StateSet* mStateSet = nullptr;
            Run mFlipbooks{};
        };

        /// @param pass the walk in progress: its sweep stamp and its counts, read at every call. Borrowed, so that the
        ///        mirror and everything resolving into it cannot come to hold two answers.
        /// @param thread the thread's content, whose image facts are shared with the emitters for the reason
        ///        `EmitterResolver` gives.
        MaterialResolver(SceneDesc& scene, const MirrorPass& pass, ThreadContent& thread)
            : mScene(scene)
            , mPass(pass)
            , mThread(thread)
        {
        }

        /// Gives back every hold an entry of the maps took, so a scene that outlives this holds
        /// nothing of it. The scene outlives it by the reference this keeps.
        ~MaterialResolver();

        MaterialResolver(const MaterialResolver&) = delete;
        MaterialResolver& operator=(const MaterialResolver&) = delete;

        /// The material slot for the chain of state sets in force at a drawable.
        Resolved resolve(std::span<const Shading> shading);

        /// Reads the chain of state sets in force at a drawable, for a thread that has no scene to
        /// resolve into. `resolve` is the same reading followed by `adopt`.
        ///
        /// @param thread that thread's own content, whose image facts are read.
        static MaterialReading read(std::span<const Shading> shading, ThreadContent& thread);

        /// Appends to `into` what the frame keys a reading of `shading` on (`ChainKeys::keyOf`): the
        /// links that state anything, root first, or the nearest link alone where none does, as
        /// `Shading::materialKey` keys an undescribed surface. Nothing for an empty chain. A chain
        /// with a controller's link on it is the walk's to key, and no reading's.
        static void chainOf(std::span<const Shading> shading, std::vector<const osg::StateSet*>& into);

        /// The material slot for a reading, held under `key`, the frame's key of its chain: added
        /// where the mirror holds none under it, with one hold taken on the entry —
        /// `MeshResolver::adopt` says why a hold. Standing only: a reading carries no controller.
        /// `sNoRow` and no hold for a null key.
        MaterialIndex adopt(const osg::StateSet* key, const MaterialReading& reading);

        /// Gives one `adopt` back, by the key the reading named. Nothing for null.
        void release(const osg::StateSet* key);

        /// Takes one hold on the material the walk in progress resolved under `key`, until `release`
        /// gives it back: a frozen subtree's, as `MeshResolver::hold`. Nothing for null.
        void hold(const osg::StateSet* key);

        /// The sea's own, keyed on the state set it has not got because a node mask is what
        /// identifies it.
        Resolved resolveWater();

        /// The state set a controller wrote over `node` this frame, or null where none writes one, which is nearly
        /// every node in a cell. One per placement of the node, rewritten in place, so a material keyed on its address
        /// is the same material next frame.
        ///
        /// **A node standing under one needs none of its own**: `ChainKeys` keys a material by every state set on its
        /// chain that states anything, so the shape under `SceneUtil::addEnchantedGlow`'s sheet, whose own state set
        /// every instance of the model shares, is one material under the glow and another beside it, and `resolve`
        /// reads it again each frame its chain stands under a controller (`Shading::mAnimatedThrough`).
        ///
        /// **Per placement and not per node**, because `SceneUtil::CopyOp` shares a drawable between the clones of a
        /// model, and a template node stands under every reference walked from it: one state set for two enchantments
        /// on one base model showed whichever was applied last.
        ///
        /// @param placement the identity of the path the walk reached `node` by, which tells its placements apart.
        Animation animate(osg::Node& node, std::size_t placement, osg::NodeVisitor* visitor);

        /// Drops every entry neither this epoch nor a hold keeps, and with it the entry's hold on
        /// its material and on every image it wore, and then the images and the animated state
        /// sets this epoch did not meet; what each held goes to `released`.
        void retire(Released& released);

        /// Reserves the identity maps once, so no frame rehashes them. `SceneExtractor` states the
        /// budgets.
        void reserve(std::size_t materials, std::size_t textures, std::size_t animated)
        {
            mMaterials.reserve(materials);
            mTextureOf.reserve(textures);
            mAnimated.reserve(animated);
            mWorns.reserve(animated);
            mFreeWorns.reserve(animated);
            mFlipbooks.reserve(static_cast<std::uint32_t>(animated));
            mAheadImages.reserve(sAheadRoom);
            mAheadTaken.reserve(MaterialTable::sFramesMost);
            mAheadFrames.reserve(MaterialTable::sFramesMost);
        }

        /// `Kept::getPastRoom`, of the materials, the textures and the animated chains.
        std::uint32_t countPastRoom() const
        {
            return mMaterials.getPastRoom() + mTextureOf.getPastRoom() + mAnimated.getPastRoom();
        }

    private:
        /// What the scene knows one image as under each encoding and wrap, and what its texels say,
        /// unset until something asks, because the walk over its texels is only worth doing for a
        /// material the answer changes. No one index: the slots are twelve, and the sweep reads the
        /// reach alone.
        struct HeldTexture
        {
            Reach mReach;

            /// The entry's hold on each slot it took, one per wrap and encoding, and empty where it
            /// took none.
            std::array<std::array<TextureHold, sTextureWrapCount>, sTextureEncodingCount> mSlots;

            /// Which of `mSlots` the table refused, a bit each. An animated material asks for its
            /// images every frame, and a full table refused each of them every frame, building the
            /// path to be refused. Per slot and not per image, because another wrap of the same
            /// file may stand already, and the table answers that one full or not.
            RefusedTakes mRefused;
            static_assert(sTextureEncodingCount * sTextureWrapCount <= 32, "a refusal bit per slot");

            /// Its facts (`ThreadContent::factsOf`), or null until a material asks.
            const ImageFacts* mFacts = nullptr;

            /// A converted slot this image stands in beside another partner than the one its slot in
            /// `mSlots` was taken beside (`TextureRow::mPartner`): a diffuse paired with two classic
            /// `_spec` maps, each pair its own base colour. Empty but in that case.
            struct OtherPair
            {
                const osg::Image* mPartner;
                TextureEncoding mEncoding;
                TextureWrap mWrap;
                TextureHold mSlot;
            };
            std::vector<OtherPair> mOtherPairs{};
        };

        /// Every image an animated material has worn, each held in `mTextureOf` for as long as the material stands.
        ///
        /// **`SceneUtil::GlowUpdater` cycles thirty-two caustic sheets at sixteen a second**, one `setTextureAttribute`
        /// a frame, and a resolver that kept only the sheet of the frame gave one back and took one up on every frame:
        /// an `extendScene` a frame with a decode and an upload in it. Thirty-two for the cycle, the largest the game
        /// ships, and a place for each of the material's other maps beside it: a ring of the cycle alone holds the
        /// diffuse map too, so every sheet change would drop the sheet due next and take it up again. One past what
        /// fits drops the oldest and counts it.
        ///
        /// **A flipbook's frames are held from the material's first frame, and by the scene's material as well**
        /// (`Ahead`, `SceneDesc::setFrames`): the controller states its list, where a glow's sheets are known only as
        /// each is shown. A texture met as the flipbook turned to it drew the device's stand-in until its file was
        /// read, grey sheets of light on an additive surface for a lap of 37 frames and longer (GitHub issue 93), and
        /// one the flipbook left before it stood was asked by nothing until its next turn. Held ahead, a change of
        /// cells waits for every frame, as for any texture a placement reads.
        struct Worn
        {
            static constexpr std::size_t sCycle = 32;
            static constexpr std::size_t sMost = sCycle + sSurfaceMapCount - 1;

            /// The flipbooks one material holds the frames of: a chain's controllers past these turn textures that
            /// arrive as they are shown.
            static constexpr std::size_t sFlipbooksMost = 4;

            /// One flipbook whose frames the material holds ahead: the controller's own list, and how the map it turns
            /// is bound, which each frame is taken as. What the frames are taken again on a change of. The list is
            /// told by where it stands, which no other can come to while this is read: the entry of `mAnimated`
            /// whose state set keys the material holds the controller for as long as a walk reads the material.
            struct Ahead
            {
                const osg::ref_ptr<osg::Texture2D>* mFrames = nullptr;
                std::size_t mFrameCount = 0;
                SurfaceMap mMap = SurfaceMap::Diffuse;
                TextureEncoding mEncoding = TextureEncoding::Colour;
                const osg::Image* mPartner = nullptr;
                std::optional<std::uint8_t> mUnit{};

                bool operator==(const Ahead& other) const = default;
            };

            std::array<const osg::Image*, sMost> mImages{};
            std::uint8_t mCount = 0;
            std::uint8_t mNext = 0;

            std::array<Ahead, sFlipbooksMost> mAhead{};
            std::uint8_t mAheadCount = 0;

            /// The images of the frames held ahead, each held in `mTextureOf`: a run of `mAheadImages`.
            Run mAheadImages{};

            /// Whether the frames changed since the scene's material was last handed them (`handAhead`).
            bool mAheadMoved = false;
        };

        /// A material, the entry's hold on it, and, where a controller rewrites it, what it has
        /// worn: a row of `mWorns`, since tens of materials wear anything and a slot of every
        /// entry holding a `Worn` inline was ten megabytes of the world's map.
        /// A row of `mWorns`.
        using WornIndex = RowIndex<struct WornRows>;

        struct HeldMaterial
        {
            MaterialHold mRow;
            Reach mReach{};
            WornIndex mWorn = sNoRow;
        };

        /// How many controllers one node's chains are applied from: an actor's root carries a glow
        /// and a fade at the most, and a controller past these is left unapplied.
        static constexpr std::size_t sMostUpdaters = 4;

        /// What hangs on a node's two chains, exactly: each chain's callbacks in order, and how many
        /// are the update chain's. A callback moved from one chain to the other, added, removed or
        /// swapped makes another shape, where a mix of the pointers into one number could not tell
        /// a cull chain `A→B` from a cull chain `A` beside an update chain `B`.
        struct ChainShape
        {
            /// The callbacks a shape holds; a node whose chains hold more is read again every frame.
            static constexpr std::size_t sMostCallbacks = 8;

            std::array<const osg::Callback*, sMostCallbacks> mCallbacks{};
            std::uint8_t mCount = 0;
            std::uint8_t mUpdates = 0;

            /// False where the chains held more than the shape has room for.
            bool mWhole = true;

            /// The shape of `node`'s chains now.
            static ChainShape of(const osg::Node& node);
        };

        /// A `ChainShape` an entry keeps: the callbacks held, so no address in it is handed to
        /// another callback while the entry stands (`ByAddress`), where a callback the game freed
        /// and a new one made at its address passed for the chains as they were. The shape each
        /// frame probes stays raw, and is held only where it changed.
        struct HeldChains
        {
            std::array<osg::ref_ptr<const osg::Callback>, ChainShape::sMostCallbacks> mCallbacks{};
            std::uint8_t mCount = 0;
            std::uint8_t mUpdates = 0;
            bool mWhole = true;

            /// Whether the chains are as they were: never where either shape was cut short.
            bool matches(const ChainShape& shape) const
            {
                return mWhole && shape.mWhole && mCount == shape.mCount && mUpdates == shape.mUpdates
                    && std::equal(mCallbacks.begin(), mCallbacks.begin() + mCount, shape.mCallbacks.begin(),
                        [](const osg::ref_ptr<const osg::Callback>& held, const osg::Callback* probed) {
                            return held.get() == probed;
                        });
            }

            /// Holds `shape`'s callbacks, and none past them.
            void hold(const ChainShape& shape)
            {
                for (std::size_t at = 0; at < mCallbacks.size(); ++at)
                    mCallbacks[at] = at < shape.mCount ? shape.mCallbacks[at] : nullptr;
                mCount = shape.mCount;
                mUpdates = shape.mUpdates;
                mWhole = shape.mWhole;
            }
        };

        /// Where an animated state set stands: a node, and the identity of the path the walk reached
        /// it by. Looked up by the address, and held by `Placed`, which keeps the node so its
        /// address cannot be handed to another while the entry stands (`ByAddress`).
        struct Placement
        {
            const osg::Node* mNode;
            std::size_t mPath;
        };

        struct Placed
        {
            explicit Placed(const Placement& at)
                : mNode(at.mNode)
                , mPath(at.mPath)
            {
            }

            osg::ref_ptr<const osg::Node> mNode;
            std::size_t mPath;

            /// What a sweep keeps of an entry it erases: the node.
            friend void keepKey(Released& released, const Placed& placed) { released.keep(placed.mNode); }
        };

        struct ByPlacement
        {
            using is_transparent = void;

            static std::size_t hash(const osg::Node* node, std::size_t path)
            {
                return std::hash<const osg::Node*>{}(node) ^ (path * 0x9e3779b97f4a7c15ull);
            }

            std::size_t operator()(const Placed& placed) const { return hash(placed.mNode.get(), placed.mPath); }
            std::size_t operator()(const Placement& at) const { return hash(at.mNode, at.mPath); }

            bool operator()(const Placed& left, const Placed& right) const
            {
                return left.mNode == right.mNode && left.mPath == right.mPath;
            }
            bool operator()(const Placed& left, const Placement& right) const
            {
                return left.mNode.get() == right.mNode && left.mPath == right.mPath;
            }
            bool operator()(const Placement& left, const Placed& right) const { return operator()(right, left); }
        };

        /// The state set a node's controllers write into at one placement, kept so that the
        /// address a material is keyed on is the same one next frame. See `animate`. An entry like
        /// any other, so the map sweeps it by the reach every entry carries.
        struct Animated
        {
            Reach mReach;

            osg::ref_ptr<osg::StateSet> mStateSet;

            /// The controllers found on the node's callback chains, in the order the rasterizer runs
            /// them, and what the chains looked like when they were found. None where the node is
            /// animated by an ancestor alone.
            std::array<osg::ref_ptr<SceneUtil::StateSetUpdater>, sMostUpdaters> mUpdaters{};
            std::size_t mUpdaterCount = 0;
            bool mSetUp = false;

            /// Each updater's `getGeneration` when this last applied it. An updater resets itself
            /// to change its defaults — a glow's end, a glow's new colour — and the node's own
            /// update consumes that before the walk applies it here, so the state set held here
            /// hears it by the number alone.
            std::array<std::uint32_t, sMostUpdaters> mGenerations{};
            HeldChains mChains;

            /// The flipbooks among `mUpdaters`, a run of `mFlipbooks`, read when the updaters are found.
            Run mFlipbooks{};
        };

        /// The textures one controller turns a unit of a state set through, a frame at a time: a
        /// `NifOsg::FlipController`'s own list, which stands for as long as the controller does.
        using Flipbook = std::span<const osg::ref_ptr<osg::Texture2D>>;

        /// Reads a whole material off the chain, which is what an arrival and a rewrite both want.
        ///
        /// @param worn what an animated material keeps, and null for a chain no controller stands on.
        Material readMaterial(std::span<const Shading> shading, Worn* worn);

        /// The material a reading comes to, with its images taken into the scene. What the reader answered about the
        /// diffuse map is taken as read, and what it left unset is asked of the image here, only where it matters.
        ///
        /// @param worn what an animated material keeps of every image it has worn, or null for one nothing rewrites.
        /// @param flipbooks the flipbooks the chain's controllers turn its maps through, whose frames `worn` holds
        ///        ahead; none without `worn`.
        Material describe(const MaterialReading& reading, Worn* worn, std::span<const Flipbook> flipbooks);

        /// Holds every frame of the flipbooks that turn a map of `described` in `worn`, each taken as the map is bound,
        /// where `worn` does not hold them already: the new frames taken before the old are given back, and what the
        /// scene's material is owed left in `mAheadFrames` for the `handAhead` that follows. A frame the texture
        /// table refuses, and one past `MaterialTable::sFramesMost`, arrives as its flipbook turns to it.
        void takeAhead(const SurfaceDescription& described, SpecularLayout layout, std::span<const Flipbook> flipbooks,
            Worn& worn);

        /// Hands the scene's `material` the frames `worn` came to hold, where they changed since it last was.
        void handAhead(MaterialIndex material, Worn& worn);

        using Entry = Identity<const osg::StateSet, HeldMaterial>::Entry;

        /// The entry `key` already holds, stamped and counted as a reuse, or the map's end. The
        /// one spelling of meeting a known material, whichever of the three ways in met it.
        Entry reuse(const osg::StateSet* key);

        /// Adds `material` under `key`, counted as an arrival.
        Entry adopt(const osg::StateSet* key, const Material& material);

        /// Gives back every hold `worn` took on the images it names, those of its frames held ahead among them.
        void releaseWorn(const Worn& worn);

        /// Gives back the hold on each image of `images`, a run of `mAheadImages`, and the run.
        void releaseAhead(Run images);

        /// Gives back what one entry holds on the scene: a material's row and what it wore, an
        /// image's slots.
        void release(HeldMaterial& held);
        void release(HeldTexture& held);

        /// A row of `mWorns` wearing nothing, a freed one where there is one.
        WornIndex takeWorn();

        /// The scene's slot for one image under one wrap and one encoding, held for as long as this names it.
        ///
        /// @param worn the material wearing it, where that material is rewritten by a controller, which keeps the
        ///        texture through the frames the controller shows another one.
        /// @param partner a converted slot's other file (`isConverted`), which the slot is named for beside `use`'s;
        ///        null for every other slot.
        TextureIndex takeTexture(const TextureUse& use, Worn* worn, TextureEncoding encoding = TextureEncoding::Colour,
            const osg::Image* partner = nullptr);

        /// What `image`'s texels say — `ImageFactCache::of`, found by the slot after the first ask.
        /// Asked only for a material the answer changes, because the first ask for a file walks its
        /// texels. Null for no image and for one `takeTexture` did not meet.
        const ImageFacts* takenFacts(const osg::Image* image);

        SceneDesc& mScene;
        const MirrorPass& mPass;

        /// Which chain each material came from, by its key, and the sea under the key it has not got
        /// — `resolveWater`. Owning, so that a key cannot go while the entry stands: see `ByAddress`.
        Identity<const osg::StateSet, HeldMaterial> mMaterials{ mPass };

        /// What each animated material has worn, a row each (`HeldMaterial::mWorn`), and the rows
        /// a material that went gave back.
        RowVector<Worn, WornIndex> mWorns;
        SlotPool<WornIndex> mFreeWorns;

        /// How many images of frames held ahead the pool holds room for before it grows: four flipbooks of the
        /// longest a known replacer ships.
        static constexpr std::uint32_t sAheadRoom = 1024;

        /// The images of every frame a material holds ahead, a run a material (`Worn::mAheadImages`).
        RunBuffer<const osg::Image*> mAheadImages;

        /// What `takeAhead` is taking, kept between calls so a flipbook's arrival allocates nothing: the images, and
        /// the frames the scene's material is handed by the `handAhead` that follows.
        std::vector<const osg::Image*> mAheadTaken;
        std::vector<MaterialFrame> mAheadFrames;

        /// The flipbooks of every animated state set, a run an entry of `mAnimated` (`Animated::mFlipbooks`).
        RunBuffer<Flipbook> mFlipbooks;

        /// Which slot each image the walk has met stands in, so an animated material re-read every
        /// frame does not build four `VFS::Path::Normalized` strings a frame. The entry is a
        /// reference, because a slot whose last material stops naming it is handed out again at
        /// once.
        Identity<const osg::Image, HeldTexture> mTextureOf{ mPass };

        /// Owning for the same reason the identity maps are: a node freed and replaced at the same
        /// address would otherwise be handed the state set the first one's controllers were writing.
        Kept<SteadyMap<Placed, Animated, ByPlacement, ByPlacement>> mAnimated{ mPass };

        /// Whether a callback class is a state set's controller (`SceneUtil::StateSetUpdater`), asked of each class
        /// once: `carriesUpdater`.
        ClassAnswers<bool, 64> mUpdaterClasses;

        /// Whether either of `node`'s chains holds a state set's controller, by the classes of its
        /// callbacks (`mUpdaterClasses`).
        bool carriesUpdater(const osg::Node& node);

        /// The extractor's. The ring's reader has its own and hands its answers over in the reading.
        ThreadContent& mThread;
    };
}
