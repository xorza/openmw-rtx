#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <osg/BoundingBox>
#include <osg/Image>

#include <components/misc/result.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/common/stepped.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/vfs/pathutil.hpp>

#include "deformertable.hpp"
#include "foldedshape.hpp"
#include "light.hpp"
#include "material.hpp"
#include "materialtable.hpp"
#include "mesh.hpp"
#include "meshtable.hpp"
#include "placementtable.hpp"
#include "refusals.hpp"
#include "restqueue.hpp"
#include "ripple.hpp"
#include "rowhold.hpp"
#include "sceneidentities.hpp"
#include "sceneorigin.hpp"
#include "sceneroom.hpp"
#include "sprite.hpp"
#include "structurerevision.hpp"
#include "surface.hpp"
#include "texturetable.hpp"

namespace Rtx
{
    /// What `SceneDesc::addMesh` answers for a mesh that brought its own deformer: both rows, the
    /// deformer's for the meshes that will share it.
    struct DeformedMesh
    {
        MeshIndex mMesh = sNoRow;
        DeformerIndex mDeformer = sNoRow;
    };

    /// What one particle system's sprites are, as `SceneDesc::addEmitter` stands them.
    struct EmitterSpec
    {
        TextureIndex mTexture{};
        BlendKind mBlend{};

        /// How wide the quads are against their own axis, per unit of `Sprite::mRadius`, or nought for sprites
        /// that face the eye. Every sprite carries an axis where this is set and none where it is not —
        /// `SpriteEmitter::mWidth`.
        float mWidth = 0.0f;

        /// The bake of `mTexture`'s alpha, or `sNoRow` — `SpriteEmitter::mLighting`.
        TextureIndex mLighting = sNoRow;

        /// Whether the sprites fall from the sky (`EMITTER_FALLS`), and whether the emitter is on the arms
        /// (`EMITTER_FIRST_PERSON`).
        bool mFalls = false;
        bool mFirstPerson = false;
    };

    /// Everything the renderer needs to know about a world, with no Vulkan and no scene graph in
    /// it, and what of the world it could not take. It keeps what it is handed, one slot for a
    /// texture however many name its path, and frees what nothing holds: deciding that two drawables
    /// are the same mesh belongs to whoever is reading the scene graph.
    class SceneDesc
    {
    public:
        /// A scene opened at nought, which grows as it is filled: a picture's, or a test's. Its identity, and the one
        /// a move leaves it, are `identities`', which outlives it.
        explicit SceneDesc(SceneIdentities& identities);

        /// A scene whose rows are reserved at `room`, as its backend's tables are, so no arrival up to
        /// the room moves a host table either.
        SceneDesc(SceneIdentities& identities, const SceneRoom& room);

        /// Moved whole: no table holds a reference to a sibling, so what a moved description's
        /// tables reach is its own. Every fact that crosses two tables is asked of this class,
        /// which hands its own members over — `addMaterial`, `addMesh`, `setMaterial`, `drop`.
        SceneDesc(SceneDesc&&) noexcept = default;
        SceneDesc& operator=(SceneDesc&&) noexcept = default;

        /// Never copied: a copy would be two descriptions under one identity, and a backend built
        /// from either would append the other's arrivals onto its own tables.
        SceneDesc(const SceneDesc&) = delete;
        SceneDesc& operator=(const SceneDesc&) = delete;
        ~SceneDesc() = default;

        /// Which description this is, for a backend that holds a slot built from one: never
        /// nought, never handed out twice by its source (`SceneIdentities`), and carried by a move, which leaves the
        /// source a fresh one — so a slot can say what it was built from without naming an address
        /// a later description may take over, and no two descriptions share one.
        SceneIdentity getIdentity() const { return mIdentity.mValue; }

        /// The room the scene was opened at, which a backend makes its tables at: one answer, the
        /// host's, to how far either side grows before a table is made again.
        const SceneRoom& getRoom() const { return mRoom; }

        /// Takes runs of the device's streams for `mesh`, packed by its reader (`PackedStreams`), files its geometry
        /// with the arrivals until the next hand-over (`MeshArrivals`) and returns the new mesh's index. The mesh must
        /// fit a block (`MeshTable::checkFits`): asserted, as a contract on the caller, which refuses what does not
        /// hold.
        ///
        /// **A static mesh is the one its content is** (`PackedMesh::mKey`): the mesh filed under its key, taken back
        /// where it rests, or a new one filed under it — so a mesh resting on the device costs nothing to place again,
        /// and two drawables of one geometry are one mesh.
        MeshIndex addMesh(const PackedMesh& mesh);

        /// A mesh that deforms, on `deformer`, the rig or the morph that poses it, whose vertex count must be this
        /// mesh's: it hands over its bind pose, which stays in the device's runs as long as the mesh does, and is a
        /// copy per instance, filed under no key.
        MeshIndex addMesh(const PackedMesh& mesh, DeformerIndex deformer);

        /// `addMesh` for a mesh that brings the skin or the targets that pose it. The deformer row
        /// and the mesh row are made in one call, so a deformer no mesh stands on cannot exist — a
        /// row nothing would free, because a deformer goes with its last mesh. The spec poses exactly
        /// this mesh's vertices (`checkPoses`) and the mesh fits a block, both asserted. A second
        /// mesh on the same skin names the deformer answered here through the overload above.
        DeformedMesh addMesh(const PackedMesh& mesh, const RigSpec& rig);
        DeformedMesh addMesh(const PackedMesh& mesh, const MorphSpec& morph);

        /// Whether a deformer of `posed` vertices can pose a mesh of `vertices`, and why not where they are
        /// of another length. Both counts come out of a content file, so whoever reads them asks
        /// this before `addMesh`, which asserts it.
        static Result<void, std::string> checkPoses(std::uint32_t posed, std::size_t vertices);

        /// Poses one deforming mesh: its bone rows or its target weights as `packRig` or
        /// `packWeights` lays them, and the box the pose reaches — the whole of what the host says
        /// about a body per frame, because its vertices are computed on the device from the bind
        /// pose. The words must be as many as the deformer's pose takes. The mesh joins
        /// `getDeformed` for the frame unless nothing moved: words equal to the ones already held
        /// write nothing, so an actor standing still costs no dispatch and no refit.
        void pose(MeshIndex mesh, std::span<const PoseWord> words, const osg::BoundingBoxf& bounds);

        /// Puts `material` in a slot of the material table, holding every texture it names, and
        /// returns it. The one way in: a material names textures, and what crosses two tables is
        /// this class's to do.
        MaterialIndex addMaterial(const Material& material);

        /// Rewrites a material in place, keeping its slot and everything standing on it — for
        /// shading that animates: a `NifOsg` flipbook or alpha controller rewrites its state set
        /// every frame and the surface wearing it is the same surface. A material that changes what
        /// traversal is told — its kind, cutout, translucent — rewrites every placement wearing it,
        /// because those go into the acceleration structure's row; a flipbook turning costs the
        /// placements nothing.
        void setMaterial(MaterialIndex material, const Material& what);

        /// Has `material` hold `frames` past the maps its row names (`MaterialTable::setFrames`): every frame of a
        /// flipbook that turns one of them, which stand before the flipbook turns to them.
        void setFrames(MaterialIndex material, std::span<const MaterialFrame> frames);

        void addLight(const Light& light);

        /// Takes one hold on a mesh, a material or a texture, and gives one back. A row arrives
        /// with none, and the drop after which nothing holds it frees it — the only way a scene
        /// loses geometry, and nothing is renumbered by it: every bottom-level acceleration
        /// structure is named by a mesh index. A material freed gives back the textures it named,
        /// and its layer and mask runs go with it. What holds a row: the identity a walk met it
        /// under, each placement standing on it, a ground cell the ring stood, and the sky's own
        /// sheets. A texture hold of nothing — `sNoRow`, or the neutral texel a layer names where
        /// the table had no room — is empty or costs nothing, and a drop of an empty hold changes no
        /// count; a mesh and a material are held by a row that is one.
        ///
        /// Each hold states its tier (`HoldTier`), which the row is counted at while it stands.
        MeshHold holdMesh(MeshIndex mesh, HoldTier tier);
        MaterialHold holdMaterial(MaterialIndex material, HoldTier tier);
        TextureHold holdTexture(TextureIndex texture, HoldTier tier);
        void drop(MeshHold&& hold);
        void drop(MaterialHold&& hold);
        void drop(TextureHold&& hold);

        /// Gives back every hold in `holds`, and empties it.
        void drop(std::vector<ReadingHold>& holds);

        /// `takeTexture` and `holdTexture` for a holder that reads the texture itself, and its drop (`ReadingHold`):
        /// the hold asks its finest level until it is given back, and is `Forced`, since what reads it is drawn
        /// whatever stands around it.
        ReadingHold takeReading(
            VFS::Path::NormalizedView path, const osg::Image& image, TextureWrap wrap = TextureWrap::Repeat);
        ReadingHold holdReading(TextureIndex texture);
        void drop(ReadingHold&& hold);

        /// One ask more of `material` at footprint `step` (`MaterialTable::ask`), and that ask given back: a cell of
        /// the ring, at its own distance. An empty ask gives nothing back. The walk's placements ask through
        /// `addInstance` and `dropInstance`.
        [[nodiscard]] MaterialAsk askMaterial(const MaterialIndex material, const std::uint8_t step)
        {
            mMaterials.ask(mTextures, material, step);
            return MaterialAsk(material, step);
        }
        void unask(MaterialAsk&& ask)
        {
            if (!ask.empty())
                mMaterials.unask(mTextures, std::exchange(ask.mMaterial, sNoRow), ask.mStep);
        }

        /// The slot `image`, read from `path`, stands in under `wrap` and `encoding`, held for the
        /// caller: what a surface, a sprite, a sky layer and a moon turn their image into —
        /// `TextureTable::take`. Empty where the table refuses it.
        TextureHold takeTexture(HoldTier tier, VFS::Path::NormalizedView path, const osg::Image& image,
            TextureWrap wrap = TextureWrap::Repeat, TextureEncoding encoding = TextureEncoding::Colour,
            const osg::Image* partner = nullptr);

        /// Places `instance` in a slot and returns it, holding its mesh and its material until the
        /// placement is dropped, so a placement on a freed row cannot exist. The slot is the
        /// placement's name for as long as it stands: the custom index a hit reads back, and what
        /// lets a mirror move a placement instead of rebuilding the list it was in. The mesh and the
        /// material it names must be live rows, which is asserted.
        PlacementIndex addInstance(const MeshInstance& instance);

        /// Empties the placement in `slot` — `PlacementTable::drop` — and gives back the holds it
        /// took on its mesh and its material.
        void dropInstance(PlacementIndex slot, Stander by);

        /// Whether every live row of every table is held, or is a texture that rests until its room is
        /// needed — what a caller that took a slot and forgot to hold it breaks: a row nothing can ever
        /// free. The extractor asks this at the end of every retire.
        bool isConsistent() const;

        /// Whether nothing stands: no live mesh, material, texture or deformer, and no placement, a
        /// texture that rests aside, which nothing names and the next world may take again. What a
        /// detached world is, and what a mirror asserts of its scene at teardown.
        bool isEmpty() const;

        /// Appends one particle system's live sprites, and the emitter `spec` says they are. The sphere
        /// is derived here rather than passed in, so the rejection test a ray makes and the sprites
        /// it would then walk cannot disagree about where they are. Nothing is added for an emitter
        /// with no live particles.
        void addEmitter(std::span<const Sprite> sprites, const EmitterSpec& spec);

        /// Empties the per-frame lists a walk rebuilds wholesale: lights, deformed meshes, sprites
        /// and emitters. Placements are not among them: they are reconciled in place through
        /// `placements()` and `dropInstance`, because a world of fifty thousand placements of which
        /// three hundred move should cost three hundred.
        void clearPlacement();

        /// Where the scene's space begins: what the lists a walk rebuilds are described about, and what a frame's
        /// eye is. The world's own until a frame names another.
        const SceneOrigin& getOrigin() const { return mOrigin; }

        /// Names the origin the next walk's lists are described about (`SceneOrigin::nearest` the eye). With those
        /// lists empty, since what stands in one was described about the origin before: after `clearPlacement`. A
        /// placement keeps its place in the world and its row a corner of its own (`InstanceRecord::mAbout`), so
        /// another origin changes no row.
        void setOrigin(const SceneOrigin& origin);

        /// The tables, for whoever builds the scene to write straight into and for whoever is
        /// handed it to read. Only what crosses tables stays on this class. Every span a table hands
        /// out is valid until the next `add` into its table and until `clearPlacement`: take it
        /// after the add and never in the same expression as one.
        MeshTable& meshes() { return mMeshes; }
        MaterialTable& materials() { return mMaterials; }
        TextureTable& textures() { return mTextures; }
        PlacementTable& placements() { return mPlacements; }
        DeformerTable& deformers() { return mDeformers; }

        const MeshTable& meshes() const { return mMeshes; }
        const MaterialTable& materials() const { return mMaterials; }
        const TextureTable& textures() const { return mTextures; }
        const PlacementTable& placements() const { return mPlacements; }
        const DeformerTable& deformers() const { return mDeformers; }

        std::span<const Light> lights() const { return mLights; }
        std::span<const Sprite> sprites() const { return mSprites; }
        std::span<const SpriteEmitter> emitters() const { return mEmitters; }

        /// What of the content handed to this scene could not be used as it stands.
        Refusals& refusals() { return mRefusals; }
        const Refusals& refusals() const { return mRefusals; }

        /// What disturbed the water this frame, for the ripple field to press. A frame's list like
        /// the sprites', cleared with the placement: a wake is a fact about a frame and not about
        /// a cell.
        std::span<const RippleImpulse> ripples() const { return mRipples; }
        void addRipple(const RippleImpulse& impulse)
        {
            mTurn.expect(Turn::Open, Turn::Walked);
            mRipples.push_back(impulse);
        }

        /// What a backend compares against to know whether the geometry, the textures and the
        /// material runs it built from are still the ones the scene holds.
        StructureRevision getStructureRevision() const
        {
            return StructureRevision{ .mMeshes = mMeshes.getRevision(),
                .mTextures = mTextures.getRevision(),
                .mMaterialRuns = mMaterials.getRunRevision() };
        }

        /// The pose a deforming mesh was last given, in words. Crosses two tables: the mesh row
        /// says where its run sits, and the deformers hold it.
        std::span<const PoseWord> getMeshPose(MeshIndex mesh) const;

        /// Every placement's own box in the world, clipped to `region` and with the water left
        /// out: the sea is one sheet a hundred and fifty cells across, so a caller asking how far the
        /// ground reaches would clear any threshold at every coastline.
        /// Both boxes are in the scene's space.
        osg::BoundingBoxf getContentBoundsWithin(const osg::BoundingBoxf& region) const;

        /// Sorts the lights so that a frame's own order is a fact about the world. `SceneUploader`
        /// makes it at the one point every path passes, because a walk may run twice — which is
        /// also where the hand-over of a scene a walk left unswept is refused (`Turn`).
        void orderLights();

        /// Settles every list the tables took a slot out of, once in a hand-over and before anything
        /// reads them: a sweep gives back thousands of slots, and a pass over a list for each was
        /// what settling at every drop cost. Files what came to rest since the last.
        void compact();

        /// **Says whether the device stands something of `texture`**, residency's word after a hand-over: a file that
        /// stands rests once nothing names it, and one that rests and stands nothing any more, its image let go of by
        /// residency, is freed.
        void standTexture(TextureIndex texture, bool stands);

        /// The same of `mesh`'s structure: a static mesh that stands rests once nothing names it, and one that rests
        /// and stands nothing any more is freed.
        void standMesh(MeshIndex mesh, bool stands);

        /// **The device stands nothing of the scene**: what a slot built anew calls, which holds nothing residency
        /// stood of the scene before. Every row that rests is freed, of every table, and every row held is said to
        /// stand nothing until residency says otherwise: residency, made to forget the scene with it, says only what
        /// changes from nothing, so a row left standing by the old build's word rested once it was let go, with
        /// nothing on the device behind it.
        void standNothing();

        /// **What rests of a table is bounded by what it holds**: no more rows rest than are held, the oldest freed
        /// first and at most `sRestingReleasedMost` of each table a call, so no one frame frees a crossing's worth.
        /// What a hand-over calls (`SceneUploader`). Residency walks every row of a table, resting ones among them, so
        /// a cache bounded by the device's room alone kept a room's frames walking the land it left: 21 k rows a
        /// hand-over where the room held 6 k (`docs/research/2026-11-20-handheld-rooms-resting.md`).
        void boundResting();

        /// The most rows of one table `boundResting` frees a call: a hand-over's frees, each a slot dropped beside the
        /// frame's own, where a room entered after the land owes tens of thousands.
        static constexpr std::size_t sRestingReleasedMost = 64;

        /// Forgets what arrived and what was freed, which a hand-over does once it has read both.
        void clearArrivals();

        /// Makes a digest of each mesh and each mask as it arrives (`MeshTable::keepDigests`,
        /// `MaterialTable::keepDigests`), which nothing reads but the harness: asked before anything arrives.
        void keepDigests()
        {
            mMeshes.keepDigests();
            mMaterials.keepDigests();
        }

        /// Says a walk is placing into this scene, and that the sweep after it has run: the
        /// extractor's two calls, at every walk and at every `retire`. What they keep is the turn
        /// below, which is what refuses a hand-over of a scene a walk left unswept.
        void noteWalked();
        void noteSwept();

    private:
        /// Where the frame stands: open to the walks that fill its lists, walked and owing the
        /// sweep after it, or handed to a backend that has read them.
        ///
        /// **A walk marks the scene until the sweep clears it, and a hand-over refuses the mark.** A
        /// walk stamps what it met and leaves what it did not standing; only the sweep takes that.
        /// Handed over between the two, the scene still holds every slot the walk stopped finding,
        /// so a crate picked up is traced once more. The mark survives `clearPlacement`, because
        /// clearing the frame's lists settles nothing of the sweep.
        ///
        /// A light, an emitter or a ripple added after the hand-over and before the next
        /// `clearPlacement` is one the frame lost or the next frame doubled, and it is asserted
        /// where it is added.
        enum class Turn
        {
            Open,
            Walked,
            Handed,
        };

        /// What `getIdentity` answers. A type of its own, so the defaulted moves carry it and
        /// leave the source a fresh one.
        struct Identity
        {
            explicit Identity(SceneIdentities& source)
                : mSource(&source)
                , mValue(source.next())
            {
            }

            Identity(Identity&& other) noexcept
                : mSource(other.mSource)
                , mValue(std::exchange(other.mValue, other.mSource->next()))
            {
            }

            Identity& operator=(Identity&& other) noexcept
            {
                if (this != &other)
                {
                    mSource = other.mSource;
                    mValue = std::exchange(other.mValue, other.mSource->next());
                }
                return *this;
            }
            ~Identity() = default;

            SceneIdentities* mSource;
            SceneIdentity mValue;
        };

        Identity mIdentity;

        Stepped<Turn> mTurn{ Turn::Open };

        TextureTable mTextures;

        /// The scene's clock, one tick a `compact`, which the tables file their rests at; and the limit on what
        /// rests.
        DeformerTable mDeformers;

        /// Every mesh, its runs, and the geometry that arrived since the last hand-over.
        MeshTable mMeshes;

        /// The materials, their terrain layers and the weights those place.
        MaterialTable mMaterials;

        /// Where everything stands and which rows a backend has to write again.
        PlacementTable mPlacements;

        SceneOrigin mOrigin;

        std::vector<Light> mLights;
        std::vector<Sprite> mSprites;
        std::vector<SpriteEmitter> mEmitters;
        std::vector<RippleImpulse> mRipples;

        Refusals mRefusals;

        SceneRoom mRoom;
    };
}
