#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <osg/Matrix>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/misc/worldposition.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/containers/steadymap.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/mirror/reading/chainkeys.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/reading/materialreading.hpp>
#include <components/rtx/mirror/reading/meshreader.hpp>
#include <components/rtx/mirror/reading/mirrorpass.hpp>
#include <components/rtx/mirror/reading/nodekind.hpp>
#include <components/rtx/mirror/reading/released.hpp>
#include <components/rtx/mirror/reading/shading.hpp>
#include <components/rtx/mirror/reading/walkcontext.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/threads/stepped.hpp>

#include "emitterresolver.hpp"
#include "frozenroots.hpp"
#include "materialresolver.hpp"
#include "meshresolver.hpp"
#include "mirroridentity.hpp"
#include "pastroom.hpp"
#include "sceneadopter.hpp"

namespace osg
{
    class Drawable;
    class Geometry;
    class Image;
    class StateSet;
}

namespace osgParticle
{
    class ParticleSystem;
}

namespace SceneUtil
{
    class LightSource;
    class MorphGeometry;
    class StateSetUpdater;
}

namespace Rtx
{
    /// What an extractor's identity maps are made with room for (`SceneExtractor`'s constructor).
    struct ExtractorRoom
    {
        std::size_t mPlacements = 0;
        std::size_t mMeshes = 0;
        std::size_t mDeformers = 0;
        std::size_t mMaterials = 0;
        std::size_t mTextures = 0;
        std::size_t mAnimated = 0;
        std::size_t mEmitters = 0;

        /// The reference roots a world walk passes rather than descends; a picture's walk has none.
        std::size_t mFrozen = 0;

        /// Effects a walk can be handed before its list of glows grows: every bolt in the air,
        /// every burst and every cast, which a fight of a dozen casters does not reach, and every
        /// actor with a flame or a lamp, which a town's torches do not.
        std::size_t mEffects = 0;
    };

    /// The world's, each the most its table holds at once (`SteadyMap::reserve`): past what every view of the
    /// suites reaches at the default ten cells of land, on vanilla content and under the Fullrest Repack with Tamriel
    /// Rebuilt, which `rooms-held` holds. The frozen roots past the Repack tour's, which met 46,265 at once on leg 40,
    /// over cell 46,11.
    inline constexpr ExtractorRoom sWorldExtractorRoom{ .mPlacements = 65536,
        .mMeshes = 16384,
        .mDeformers = 2048,
        .mMaterials = 16384,
        .mTextures = 8192,
        .mAnimated = 4096,
        .mEmitters = 2048,
        .mFrozen = 65536,
        .mEffects = 256 };

    /// A picture's subject: a doll dressed in every slot with a weapon drawn and a spell held, with
    /// room to spare, so a change of clothes rehashes nothing either.
    inline constexpr ExtractorRoom sSubjectExtractorRoom{ .mPlacements = 1024,
        .mMeshes = 1024,
        .mDeformers = 256,
        .mMaterials = 1024,
        .mTextures = 1024,
        .mAnimated = 256,
        .mEmitters = 256,
        .mFrozen = 0,
        .mEffects = 64 };

    /// **What a walk is told of its frame, at its call**: read while the walk runs and kept past it by nothing, so no
    /// span outlives the call that lent it and nothing told for one walk stands for the next.
    struct WalkTold
    {
        /// The game's own frame, which is what tells a semi-active `SceneUtil::Skeleton` it was reached. A caller with
        /// no actors in its graph can leave it.
        std::size_t mFrame = 0;

        /// Where the walk is looked at from, for a billboard to face: the camera's own basis, `viewBasisOf` its
        /// inverse view. Nothing leaves a billboard at its base rotation.
        ///
        /// **Read per billboard, because a `NifOsg::AutoTransform` turns only under a cull visitor** (`computeMatrix`
        /// asks the visitor for a `CullStack` and takes its last rotation otherwise) and no walk in this renderer is
        /// one. What a cull hands it is the eye, the look and the up in the node's own frame, and that is what the
        /// walk hands `computeMatrixForFrame` instead.
        std::optional<ViewBasis> mEye{};

        /// The stable identities of the nodes the game put somewhere else in one step since the last walk (a door, a
        /// teleport), whose placements the walk stands with no motion (`PlacementTable::jump`), so a history from
        /// where they stood is refused where they stand. Ascending, each once.
        std::span<const std::uint64_t> mJumped{};
    };

    /// Mirrors an OpenSceneGraph subtree into a `SceneDesc`. The identity maps live across calls,
    /// so the same geometry met again resolves to the mesh already uploaded rather than to a copy,
    /// and the mirror is incremental instead of a rebuild per frame.
    class SceneExtractor : public SceneAdopter
    {
    public:
        /// @param context what every walk on this thread shares — `WalkContext`. The game hands the
        ///        frame thread's to the world's walk and to every traced view's.
        /// @param room what the identity maps are reserved at, once, so no frame rehashes one.
        /// @param placed what the walk's placements hold their rows at: the world's are shown, a picture's forced.
        SceneExtractor(SceneDesc& scene, WalkContext& context, const ExtractorRoom& room, HoldTier placed);

        /// Gives back every hold the maps took on the scene — every placement, every row, every
        /// texture — so a scene that outlives this holds nothing of it. The scene outlives it by
        /// the reference this keeps.
        ~SceneExtractor() override;

        /// Pinned: its resolvers and its keys hold references to its scene, its pass and one another.
        SceneExtractor(const SceneExtractor&) = delete;
        SceneExtractor& operator=(const SceneExtractor&) = delete;

        /// Which nodes the walks may descend into, as an `osg` traversal mask: what keeps the mirror out of subtrees
        /// the ray tracer answers for itself, such as the sky's mask, without knowing what a sky is, and out of what
        /// the content hides.
        ///
        /// **Every node, until an owner states less.** The bit a hidden node carries is the engine's own and this
        /// component cannot name it, so a default that subtracted it had to ask `NifOsg::Loader` at the moment the
        /// extractor was built, an answer that depends on whether anything has told the loader yet. A default that is
        /// plainly everything is wrong where it shows rather than where it does not.
        void setTraversalMask(osg::Node::NodeMask mask) { mTraversalMask = mask; }

        /// Which nodes are the world's water, as an `osg` node mask. None by default. Water reaches here as an ordinary
        /// blended quad, so without this it is shaded as a painted surface: every shallow goes black under a shadow ray
        /// and there are no waves or caustics. A drawable is water when its own mask carries no bit outside this one,
        /// because a node mask defaults to all ones. The harness places an analytic sea of its own (`addWater`).
        void setWaterMask(osg::Node::NodeMask mask) { mWaterMask = mask; }

        /// Names the node mask the game puts on the root of a class of thing (an actor, an effect, the player's own
        /// arms in first person) by the same rule as the water's. Everything under such a node is placed as that class,
        /// for a camera's cull mask to keep or leave out (`InstanceClass`). The harness names nothing here, so
        /// everything it walks is `Static`.
        void setClassMask(InstanceClass what, osg::Node::NodeMask mask);

        /// How far under a walk's root a `SceneUtil::StableIdentity` is looked for: nought is the root alone, which is
        /// what a caller that stamps nothing wants. The game stamps the scene root's children and grandchildren and
        /// says two; a look deeper than the stamps go is a line of every node loaded for nothing.
        void setStampDepth(std::uint32_t depth) { mStampDepth = depth; }

        /// The world's clock, in seconds, once per frame: what everything the graph animates is driven by.
        /// `SceneUtil::FrameTimeSource` reads the simulation time off the visitor's frame stamp, so a mirror with a
        /// clock of its own would run the game's fires while the game is paused.
        ///
        /// **And the emitters' clock, moved on by `step`**: the world's step this frame stands for, however a script
        /// scales it, and nought where the game stood paused, as the rasterizer's cull hands `osgParticle` the world's
        /// step. A step and not the gap since the last call, because the clock may be set as well as stepped (a harness
        /// standing a world at a moment) and a gap of an hour is three hundred and sixty thousand particles of a plume
        /// in one frame. The first call only starts it, and a step backward is none. Also the sequence every emitter's
        /// once-per-frame guard is kept against, so however many walks reach one, exactly one of them steps it.
        void stepClock(double seconds, double step);

        /// Walks `node` and places what it finds by `transform`, under `anchor`. A subtree, and it never reaches the
        /// ring: the precipitation node would otherwise place the ground a second time. `WorldWalk` is what
        /// means the whole of it.
        ///
        /// @param anchor what the caller is placing, stable for as long as it stands. A node path does not identify a
        ///        placement on its own: OpenMW hands out one template node per model, and a hundred crates are a
        ///        hundred calls on that node differing only in `transform`. A caller that walks one whole graph can
        ///        pass zero.
        /// @param told what the walk is told of its frame (`WalkTold`), read at this call and kept past it by nothing.
        ExtractionStats extract(
            const osg::Node& node, const osg::Matrixd& transform, std::size_t anchor, const WalkTold& told = {});

        /// The walk that is the whole world, open for what the graph does not parent: below.
        class WorldWalk;

        /// `extract`, for what the weather drops: every emitter met under `fall` is placed as one whose sprites a roof
        /// keeps off (`MirrorPass::mFalls`). The precipitation's walk and nothing else, because a hearth's smoke under
        /// a roof is where it belongs.
        ///
        /// **Stood at `eye`**: the drops hang under the sky's camera-relative transform, so their particles are placed
        /// about the origin, and the eye they were driven with is the one place the box travels nowhere: a sprite's
        /// travel between two frames is then its fall.
        ///
        /// @param fall the sky manager's rain box or its driven effect, or null for a world with nothing of that kind
        ///        over it or a fall the game hides: under water it freezes the drops where they stand, and walked
        ///        anyway they hang in the air.
        /// @param anchor as `extract` takes it: the rain and the driven effect are two roots the walk cannot tell apart
        ///        by structure.
        ExtractionStats extractPrecipitation(
            const osg::Node* fall, const Misc::WorldPosition& eye, std::size_t anchor, const WalkTold& told = {});

        /// Opens the letting go of everything the walks stood and the ring held, for a world that is detached: the
        /// ring, already told of no world, gives its holds back between this and `closeDetach`. The epoch moves on
        /// first, so a hold given back is given back off an entry of an earlier one and owes the sweep, which then
        /// keeps nothing stamped: what this epoch reached is nothing.
        void openDetach();

        /// Lets go of what the walks stood and sweeps, which keeps nothing but what is held, because a walk that will
        /// not happen has met nothing. What is left of the world in the scene is nothing, which `SceneDesc::isEmpty`
        /// says.
        Retirement closeDetach();

        /// Drops everything the walks since the last call did not find, placements included, and with it the holds
        /// those entries took on the scene's rows, which a row goes with the last of. Only sound where the walks were
        /// the whole of what the scene is of, which every caller's are: the world's frame and a picture's subject are
        /// each re-walked whole. Also the only thing that lets go of the identity maps, which own their keys, so a
        /// caller that never retires holds every drawable it has ever walked.
        ///
        /// **Between the last walk and the hand-over, which the scene enforces.** Handed over before this, the scene
        /// still holds what the walk stopped finding: `SceneDesc::noteWalked` marks the scene at every walk and this is
        /// what clears the mark, and a hand-over of a marked scene is a call out of its turn.
        Retirement retire();

        /// What the sweeps and the thaws let go of since the owner last handed it over: the roots
        /// a walk stopped meeting, and the game's objects the maps held. **The owner owes the
        /// hand-over**, to whatever releases the game's own, and clears it after; until then it
        /// keeps a cell the world unloaded alive.
        Released& getReleased() { return mReleased; }

        /// How many entries arrived past the room this was made with (`ExtractorRoom`), ever, by table, the list of
        /// glows among them: each a rehash or a growth on the frame it happened.
        PastRoom countPastRoom() const
        {
            return PastRoom{ .mPlacements = mPlacements.getPastRoom(),
                .mMeshes = mMeshes.countPastRoom(),
                .mMaterials = mMaterials.countPastRoom() + mAnimator.getPastRoom(),
                .mEmitters = mEmitters.countPastRoom(),
                .mFrozen = mFrozen.getPastRoom(),
                .mChainKeys = mChainKeys.getPastRoom(),
                .mGlows = mGlowsPastRoom };
        }

    private:
        /// Where the extractor stands: between walks, inside one, or inside a detach. A walk inside a walk would
        /// point the pass at a second set of counts and lose the first's, and a retire inside one
        /// would sweep what the walk is about to stamp; both are asserted where they happen.
        enum class Phase
        {
            Between,
            Walking,
            Detaching,
        };

        /// Whether what a walk places stands or falls, as the precipitation's does (`MirrorPass::mFalls`).
        enum class Placed : std::uint8_t
        {
            Standing,
            Falling,
        };

        /// The pass opened for one walk and closed however the walk ends: the counts pointer back to null, the falls
        /// flag cleared, no reference's record left open and the phase back to `Between`, on the ordinary return and on
        /// a throw alike. A resolver reached after a walk that threw would otherwise count into an unwound local.
        class WalkGuard
        {
        public:
            WalkGuard(SceneExtractor& extractor, ExtractionStats& stats, Placed placed);
            ~WalkGuard();

            WalkGuard(const WalkGuard&) = delete;
            WalkGuard& operator=(const WalkGuard&) = delete;

        private:
            SceneExtractor& mExtractor;
        };

        /// What the ring may do, and nothing else may. `Rtx::SceneAdopter` is implemented privately, so its calls are
        /// reachable through that interface and not in front of every reader of this class. The two adoptions mean
        /// anything only inside a walk; the two releases are allowed inside a detach as well (`openDetach`) because
        /// giving a hold back reads nothing of a walk.
        MeshIndex adoptMesh(const osg::Drawable& drawable, const PackedMesh& reading) override
        {
            mPhase.expect(Phase::Walking);
            return mMeshes.adopt(drawable, reading);
        }
        MaterialResolver::Resolved adoptMaterial(const MaterialReading& reading,
            std::span<const osg::StateSet* const> chain, std::span<const FlippedMap> flipped) override;
        void releaseMesh(const osg::Drawable& drawable) override { mMeshes.release(drawable); }
        void releaseMaterial(const osg::StateSet* key) override { mMaterials.release(key); }
        SceneDesc& getScene() override { return mScene; }
        ExtractionStats& getStats() override { return mPass.getStats(); }

        /// Walks the graph and hands every geometry it meets to the extractor, through the calls
        /// below, which nothing else may make.
        class Traversal;

        /// The glows a walk is inside, as indices into the extractor's.
        struct WalkGlows
        {
            /// The effect's. Opened where the class first turns `Effect` and carried down as the class
            /// is: an effect stated anywhere under an effect is the outer one's.
            std::optional<std::size_t> mEffect;

            /// The actor's, where something under it asked (`flameGlow`). Read only under an actor, whose
            /// root clears it, so what a child opened its siblings share.
            std::optional<std::size_t> mActor;
        };

        /// Places one light. The graph and not the content files, because that is where a light that moves with the
        /// thing carrying it exists: a torch in an NPC's hand is no cell record.
        /// @param glows what the walk is inside, whose glow the light takes the place of.
        /// @param owner the class of the placement the light hangs under, which a view hides it with.
        /// @param glowRadius how wide the glowing part of the light's model stands in the world, where it says.
        void addLight(const SceneUtil::LightSource& source, const osg::Matrixd& place, double simulationTime,
            WalkGlows& glows, InstanceClass owner, std::optional<float> glowRadius);

        /// Opens the glow of a magic effect the walk has entered (`Rtx::Glow`) and returns its index, which the walk
        /// carries down the effect's subtree. Not yet a lamp, because the effect's flames are read after the walk, with
        /// the other emitters; `walk` makes the lamps once they are. `owner` is the class the effect stands under,
        /// which its lamp answers to.
        std::size_t openGlow(InstanceClass owner);

        /// The glow a flame or a lamp under a placement of class `what` belongs to: the effect the walk
        /// is inside, or else an actor's, opened by the first thing under the actor to ask, so an actor
        /// with no flame and no lamp costs the list of glows nothing. Nothing outside both.
        std::optional<std::size_t> flameGlow(WalkGlows& glows, InstanceClass what);

        /// Resolves one drawable and places it. `place` is handed over rather than worked out from `path`, because
        /// `osg::computeLocalToWorld` rebuilds the whole chain from the root for every drawable. A drawable and not an
        /// `osg::Geometry`, because a skinned body is an `osg::Drawable` over a source geometry (the bind pose) beside
        /// the rig that poses it.
        ///
        /// @param glows what the walk is inside: an effect's takes the drawable's sheets as well as its flames, and an
        ///        actor's its flames alone.
        /// @param jumped whether the drawable stands under a node `WalkTold::mJumped` names.
        /// @param lampBody whether the drawable is the model of a light that gives light (`MeshInstance::mLampBody`).
        /// @param path the walk's path to the drawable — `MeshResolver::resolve`.
        ///
        /// Answers whether the placement changes between frames on its own — a particle system, the sea, a mesh that
        /// deforms — which keeps a reference root above it walked.
        bool addDrawable(const osg::Drawable& drawable, std::size_t who, std::span<const Shading> shading,
            const osg::Matrixd& place, InstanceClass what, WalkGlows& glows, bool jumped, bool lampBody,
            std::span<osg::Node* const> path);

        /// The state set a controller wrote over a node this frame, or null where none writes one, with its flipbooks:
        /// `StateSetAnimator::animate`, which says why a node under one needs none. Applied here rather than left to a
        /// callback: a `SceneUtil::StateSetUpdater` as a cull callback writes a state set that exists only inside a
        /// cull traversal, and as an update callback alternates the node's own between two copies, so a material keyed
        /// on the address is added and swept once a frame. One state set per placement of the node, rewritten in place,
        /// keeps the address stable.
        ///
        /// @param placement the identity of the path the walk reached `node` by.
        StateSetAnimator::Animation animate(osg::Node& node, std::size_t placement);

        /// Whether a drawable carrying `mask` is the world's water.
        bool isWater(osg::Node::NodeMask mask) const;

        /// The class a node carrying `mask` states, or nothing where it states none. Asked by the
        /// walk at every node, which is why it is not the drawable's own question like water.
        std::optional<InstanceClass> classOf(osg::Node::NodeMask mask) const;

        /// Whether `mask` carries no bit outside `named`, which is what both questions above ask.
        static bool carriesOnly(osg::Node::NodeMask mask, osg::Node::NodeMask named);

        /// Which walk opens: a picture's or a subtree's, or the world's, whose reference roots may be frozen and
        /// passed, as the one walked again every frame over the same graph.
        enum class Walks : std::uint8_t
        {
            Subtree,
            World,
        };

        /// What every walk begins with, inside its guard: the scene marked, and the graph descended.
        void openWalk(const osg::Node& node, const osg::Matrixd& transform, std::size_t anchor, const WalkTold& told,
            Walks walks);

        /// What every walk ends with, once all it stands has been stepped: the emitters read, and the effects' lamps
        /// made of them.
        void closeWalk(ExtractionStats& stats);

        /// The walks that stand nothing beside the graph, whole.
        ExtractionStats walk(const osg::Node& node, const osg::Matrixd& transform, std::size_t anchor,
            const WalkTold& told, Placed placed);

        /// The maps a frozen root's keys are held in, handed to `mFrozen` at each call.
        FrozenRoots::Holders frozenHolders() { return { mPlacements, mMeshes, mMaterials, mReleased }; }

        SceneDesc& mScene;

        /// What kind each class this walk meets is, node or drawable. A member because the
        /// answers are a fact about the classes in the world rather than about one frame, and
        /// before the walk, which reads it.
        NodeKinds mKinds;

        /// The walk itself, made once rather than per call, because the chain of state sets it
        /// refills as it descends would be a per-frame allocation as a local.
        std::unique_ptr<Traversal> mWalk;

        /// What this thread's walks share, the owner's.
        WalkContext& mContext;

        /// What the walk's placements hold their rows at.
        HoldTier mPlaced;

        /// Every node until the owner states a mask (`setTraversalMask`).
        osg::Node::NodeMask mTraversalMask;

        /// See `setStampDepth`.
        std::uint32_t mStampDepth = 0;

        /// Which drawables are the sea. Zero means none of them, which is every caller that has not
        /// said otherwise.
        osg::Node::NodeMask mWaterMask = 0;

        /// The root mask of each class but `Static`, which is what a node states none of. Zero
        /// means the class is never stated, which is every caller that has not said otherwise.
        struct ClassMask
        {
            InstanceClass mClass{};
            osg::Node::NodeMask mMask = 0;
        };
        std::array<ClassMask, 3> mClassMasks{ ClassMask{ InstanceClass::Actor }, ClassMask{ InstanceClass::Effect },
            ClassMask{ InstanceClass::FirstPerson } };

        /// Every effect this walk entered, in the order it entered them. Which of them the walk
        /// is inside is the traversal's, carried down the subtree beside the class. Reserved once,
        /// `ExtractorRoom::mEffects`.
        std::vector<Glow> mGlows;

        /// How many effects a walk opened past the room the list was made with, ever: each a
        /// growth that moved every glow.
        std::uint32_t mGlowsPastRoom = 0;

        /// Which sweep is current, and where the walk in progress puts its counts. Declared before
        /// the walk and every resolver below, which borrow it rather than keep a copy that could
        /// fall behind.
        MirrorPass mPass;

        Stepped<Phase> mPhase{ Phase::Between };

        /// Which slot each placement holds, and when it was last met. One lookup a placement a
        /// frame, and the scene keeps the transform.
        Kept<SteadyMap<std::size_t, Known<PlacementIndex>>> mPlacements{ mPass };

        /// The drawables the walk met, and what poses the ones that deform.
        MeshResolver mMeshes{ mScene, mPass, mContext.mContent.mPreprocessor };

        /// The state sets the graph's controllers write, a placement each. Before the materials read off them.
        StateSetAnimator mAnimator{ mPass };

        /// What the content says each surface is, and the textures those name.
        MaterialResolver mMaterials{ mScene, mPass, mContext.mContent, mAnimator };

        /// The keys the walk's chains of state sets fold to, which `mMaterials` holds its entries
        /// under, and the ring's readings as they are adopted.
        ChainKeys mChainKeys{ mPass };

        /// What a groundcover reading's key is paired with last (`MaterialReading::mGroundcover`):
        /// an empty state set of the walk's own, standing for the override no chain states.
        const osg::ref_ptr<const osg::StateSet> mGroundcoverOverride = new osg::StateSet;

        /// The particle systems the walk met, and the sprite textures they hold.
        EmitterResolver mEmitters{ mScene, mPass, mContext.mContent };

        /// The reference roots the world walk passes rather than descends.
        FrozenRoots mFrozen;

        /// Kept and refilled: `Released::take` keeps its room.
        Released mReleased;

        /// The number of the world walk in progress or last made, which a frozen run it met
        /// carries, and the traversal mask the frozen subtrees were walked under: a mask that
        /// changes is a view that sees another part of every subtree.
        std::uint32_t mWorldWalk = 0;
        osg::Node::NodeMask mFrozenMask = 0;

        /// How many meshes and materials the scene had freed at the last retire, which the next
        /// one counts what went from.
        std::uint64_t mMeshesFreed = mScene.meshes().getFreedCount();
        std::uint64_t mMaterialsFreed = mScene.materials().getFreedCount();
    };

    /// **`SceneExtractor::extract`, for the walk that is the whole world** (the one `retire` is sound after), open from
    /// the graph's descent until `close` for what the graph does not parent: the cell ring's ground, statics and lamps,
    /// which have no node anywhere. The ring is collected inside it, for the same frame and through the extractor it
    /// was made on, so what it stands is of one epoch, one set of counts and one sweep with everything else. Whoever
    /// owns both calls both, and neither names the other.
    ///
    /// **At the world's own frame and no transform above it**, because what it freezes is keyed on each root's face
    /// (`FrozenRoots`), and a root that moved would leave every frozen run where it stood.
    class SceneExtractor::WorldWalk
    {
    public:
        /// Descends the graph. A descent that throws leaves the extractor between walks, as `WalkGuard` closes it.
        WorldWalk(SceneExtractor& extractor, const osg::Node& root, std::size_t anchor, const WalkTold& told);

        /// Closed by then, unless a throw is on its way out.
        ~WorldWalk();

        WorldWalk(const WorldWalk&) = delete;
        WorldWalk& operator=(const WorldWalk&) = delete;

        /// Thaws the roots the descent did not meet, reads what the walk stood, and lets go of the extractor. Once.
        ExtractionStats close();

    private:
        SceneExtractor& mExtractor;
        ExtractionStats mStats;
        std::optional<WalkGuard> mWalking;
    };
}
