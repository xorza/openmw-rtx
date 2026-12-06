#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <osg/BoundingBox>
#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/misc/digestwords.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/shaders/scene.h>

#include "foldedshape.hpp"
#include "restqueue.hpp"
#include "sceneorigin.hpp"
#include "uvdensity.hpp"
#include "worldtransform.hpp"

namespace Rtx
{
    /// How many sets of texture coordinates past the first `extra` coordinates hold over `vertices` vertices, laid set
    /// after set (`MeshArrays::mExtraTexCoords`): nought for a mesh that carries none.
    constexpr std::uint32_t extraSetsOf(const std::size_t extra, const std::size_t vertices)
    {
        return vertices == 0 ? 0u : static_cast<std::uint32_t>(extra / vertices);
    }

    /// One mesh's vertices and its triangles, as everything that hands a mesh over states them.
    /// The attribute arrays are parallel: each is either empty or exactly as long as `mPositions`,
    /// and one vertex id indexes all of them. `mIndices` is mesh-local and a whole number of
    /// triangles.
    struct MeshArrays
    {
        std::span<const osg::Vec3f> mPositions;

        /// Empty where the geometry names no normal, which is read as "use the triangle's plane".
        std::span<const osg::Vec3f> mNormals{};

        std::span<const osg::Vec2f> mTexCoords{};

        /// The sets of texture coordinates past the first, laid set after set, as many as `extraSetsOf` says, up to
        /// `Shaders::TEXCOORD_EXTRA_SETS_MOST`; empty for nearly every mesh. The vanilla dark maps read a second on
        /// fourteen of their thirty-six records, and a replacer's window a third (`docs/research/
        /// 2026-11-28-texture-coordinate-sets.md`): a mesh that binds an array other than unit nought's at any unit
        /// carries it here, each distinct array once — `mUnitSets` says which units read which.
        std::span<const osg::Vec2f> mExtraTexCoords{};

        /// Which set each texture unit reads, `Shaders::UNIT_SET_BITS` a unit: nought for `mTexCoords`, `k` for the
        /// `k`th of `mExtraTexCoords`. What the geometry bound at each unit, which a material sharing a state set
        /// across geometries cannot know — `GpuMesh::mUnitSets`.
        std::uint32_t mUnitSets = 0;

        /// The per-vertex colour, in linear light. Empty is white. Decoded where it is read and not
        /// where it is used, because a blend of display-encoded bytes is not the encoding of the
        /// blend and a hit interpolates across a triangle.
        std::span<const osg::Vec3f> mColours{};

        /// The tangent a normal map is read through, with the bitangent's handedness in `w`:
        /// `osgUtil::TangentSpaceGenerator`'s, which `Shader::MapVisitor` builds under a normal map
        /// at load, as the rasterizer's shader visitor does. Empty for a mesh no normal map is read
        /// through.
        std::span<const osg::Vec4f> mTangents{};

        std::span<const std::uint32_t> mIndices{};

        /// Whether its indices are one list many meshes carry alike, a land cell's ground as every cell of one shape
        /// triangulates it: the table keeps one run of them, which every such mesh names (`MeshTable`).
        bool mSharedIndices = false;
    };

    /// What a camera's cull mask sorts a placement by: the rasterizer's `Mask_Actor | Mask_Player`,
    /// `Mask_Effect` and `Mask_FirstPerson`, and `Static` for everything that states none of them.
    /// The innermost stated class stands for the path; the rasterizer culls on every stated mask
    /// along it, but no camera in the engine has a mask where the two differ.
    enum class InstanceClass : std::uint8_t
    {
        Static,
        Actor,
        Effect,
        FirstPerson,
    };

    /// The instance-mask bit a class is placed with. Water stands in for the class where the
    /// material is water, in `recordOf`.
    inline std::uint32_t classBit(const InstanceClass what)
    {
        switch (what)
        {
            case InstanceClass::Actor:
                return Shaders::MASK_ACTOR;
            case InstanceClass::Effect:
                return Shaders::MASK_EFFECT;
            case InstanceClass::FirstPerson:
                return Shaders::MASK_FIRST_PERSON;
            case InstanceClass::Static:
                break;
        }

        return Shaders::MASK_STATIC;
    }

    /// Who put a placement in its slot, and so who alone may move it or take it out: the frame's
    /// walk of the graph, or the cell ring standing the distance. Two owners write one table, each
    /// keeping the slots it took; a slot one lost track of and the other took over would be drawn
    /// where the wrong owner put it, and nothing would say so. So every write names its owner, and
    /// the table asserts it.
    enum class Stander : std::uint8_t
    {
        Walk,
        Ring,
    };

    /// One mesh placed in the world: a row of the top-level acceleration structure. Not `Instance`,
    /// which in the backend's namespace is the graphics API's instance a device comes from.
    struct MeshInstance
    {
        /// Object space to world space.
        WorldTransform mTransform{};

        MeshIndex mMesh = sNoRow;
        MaterialIndex mMaterial = sNoRow;

        /// What the placement's holds on its mesh and its material state: the walk's are shown, a picture's forced.
        HoldTier mTier = HoldTier::Shown;

        /// How much of this placement is there — the fade the game is applying to one actor, with
        /// Invisibility and Chameleon, which ride the same pair of uniforms. On the placement and
        /// never on the material, because `SceneUtil::CopyOp` shares state sets and every actor
        /// built from one body part reads one material. One for nearly everything.
        float mOpacity = 1.0f;

        /// Which class of thing this is, for a camera's cull mask to keep or leave out. The
        /// innermost node on its path that stated a class; `Static` where none did.
        InstanceClass mClass = InstanceClass::Static;

        /// Whether the face this shows is the one wound clockwise, as the state stack above it
        /// says: a content file's `NiStencilProperty`, or `SceneUtil::attach` over a left body part
        /// it mirrors. **On the placement and never on the material**, for the reason `mOpacity`
        /// gives: the left part and the right one share the state set a material is keyed on, and
        /// the clockwise front hangs above it on the left one alone. `InstanceRecord::mFlipFacing`
        /// is where it meets the placement's own mirror.
        bool mClockwise = false;

        /// Whether this is the model of a light that gives light — a lantern's paper — so a diffuse
        /// bounce takes no glow from it: its lamp delivers that light already
        /// (`SceneUtil::LampBody`, `givesLight`).
        bool mLampBody = false;

        /// Who stood it, which is who may move it or drop it. The walk's unless the ring says so.
        Stander mStander = Stander::Walk;

        /// **What the placement is, as every run of the same content names it** (`placementKeyOf`): what the trace
        /// draws its soft edges and see-through chances by and settles a tie between coincident sheets by. Never
        /// its slot, which follows the order the ring's cells arrived in from the reader's thread.
        std::uint32_t mKey = 0;

        /// The mesh's own box as this places it about `origin`: the box around its eight corners carried through
        /// the transform, which is eight transforms against a vertex's several hundred. Invalid
        /// where `box` is.
        osg::BoundingBoxf placedBox(const osg::BoundingBoxf& box, const SceneOrigin& origin) const
        {
            osg::BoundingBoxf placed;
            if (box.valid())
            {
                const osg::Matrixf transform = origin.about(mTransform);
                for (std::uint32_t corner = 0; corner < 8; ++corner)
                    placed.expandBy(box.corner(corner) * transform);
            }

            return placed;
        }
    };

    /// The uniform scale a placement carries, as the length of its first basis row. Morrowind
    /// scales references uniformly, and so does every effect the game stands, so one row says
    /// what a sprite's size in its system's own units, or a mesh's box in its own, is worth in
    /// the world.
    inline float placedScale(const osg::Matrixf& place)
    {
        return osg::Vec3f(place(0, 0), place(0, 1), place(0, 2)).length();
    }

    /// The same of a placement as it stands in the world, whose linear part is the row's.
    inline float placedScale(const WorldTransform& place)
    {
        return osg::Vec3f(place.linear(0, 0), place.linear(0, 1), place.linear(0, 2)).length();
    }

    /// How a mesh's vertices are re-posed every frame, where they are: by bone rows through a rig,
    /// by target weights through a morph, or not at all. `NifOsg` never makes a geometry both.
    enum class Deform : std::uint8_t
    {
        None,
        Rig,
        Morph,
    };

    /// Where one mesh's vertices and indices sit in the device's shared streams — shared because a
    /// cell holds thousands of meshes and the GPU wants one buffer anyway.
    /// **What a static mesh is, as one 128-bit digest of everything it is made of** (`PackedMesh::mKey`): its arrays
    /// and its shape, so a mesh resting on the device is found again by whatever reads the same geometry — the same
    /// model loaded again after its template left the resource cache, or another model shipping it — and the host keeps
    /// none of it (`docs/architecture.md`, "One residency policy for the content").
    struct MeshKey
    {
        Misc::DigestWords mWords{};

        bool operator==(const MeshKey& other) const = default;
    };

    /// A key's hash for a table: its first word, since a key is a hash already.
    struct MeshKeyHash
    {
        std::size_t operator()(const MeshKey& key) const noexcept { return static_cast<std::size_t>(key.mWords[0]); }
    };

    /// What a mesh that deforms holds of its deformer, made as the mesh is stood on it (`DeformerTable::stand`).
    struct DeformedBy
    {
        /// The rig or the morph that poses it, into `DeformerTable::getRows`.
        DeformerIndex mDeformer;

        /// Where this mesh's bind pose sits among the deforming meshes' vertices, which is what a
        /// backend's bind table is indexed by. A run as long as `MeshRange::mVertices` beside the mesh's
        /// own, allocated only for a mesh that deforms: the shared vertex buffers hold every mesh,
        /// and a bind table that mirrored them would hold megabytes of the cell for a few bodies.
        std::uint32_t mBindOffset = 0;

        /// Where this mesh's pose starts in `DeformerTable::getPoses`, in words. The count is the
        /// deformer's.
        std::uint32_t mPoseOffset = 0;

        /// Whether a pose has been written since the mesh arrived. The first pose names the mesh
        /// whatever it is, so a body whose first pose happens to equal the zeroed rows still
        /// reaches the device.
        bool mPosed = false;
    };

    struct MeshRange
    {
        /// Where this mesh's vertices sit, which the positions, the normals and the texture
        /// coordinates are all indexed by.
        Run mVertices;

        /// Where its indices sit. They are mesh-local, so a triangle's vertex is
        /// `mVertices.mOffset` plus what the index says.
        Run mIndices;

        /// What its indices are filed under where it shares them (`MeshArrays::mSharedIndices`): the run goes back once
        /// the last mesh naming it goes. Nothing for a mesh whose run is its own.
        std::optional<MeshKey> mSharedIndexKey;

        /// Where its sets of texture coordinates past the first sit, laid set after set, in a buffer of their own
        /// that only the meshes carrying one take from — a count of nought for every other mesh, which is nearly all
        /// of them. The shared attribute buffers hold every vertex of the world, and a fourth one that mirrored them
        /// would hold megabytes of a cell for twenty-two models.
        Run mExtraTexCoords;

        /// Which set each unit reads — `MeshArrays::mUnitSets`.
        std::uint32_t mUnitSets = 0;

        /// Whether any of the mesh's vertices has a tangent — `MeshArrays::mTangents` — which is
        /// what a hit asks before it reads its triangle's three.
        bool mTangents = false;

        /// What the fold found this mesh's triangles to be. `Rtx::FoldedShape` says what each half
        /// means; the scene keeps them and draws nothing from them.
        FoldedShape mShape;

        /// What poses it, for a mesh `SceneDesc::pose` poses again — a skinned body, a morphed face — which is what
        /// tells a backend to build its structure so it can be refitted rather than built again. Nothing for a mesh
        /// that stands. Which kernel poses it is the deformer's to say, `DeformerTable::kindOf`.
        std::optional<DeformedBy> mDeformed;

        /// The box this mesh's vertices fit in, in the space they are stated in. Invalid where the
        /// slot is free. Taken once as the vertices arrive, and for a mesh that deforms from what
        /// the caller says the pose reaches, because the posed vertices are on the device; that is
        /// what lets a question about where a scene reaches be eight transforms per instance.
        osg::BoundingBoxf mBounds;

        /// The least texture it lays on a unit of its surface, as its reader measured it (`UvDensity`): what a
        /// placement of it asks of its material's textures by its distance.
        UvDensity mUvDensity{};

        /// What a static mesh is filed under (`PackedMesh::mKey`), which it rests under once nothing places it, and
        /// found again by whatever reads the same geometry; nothing for a mesh that deforms, a copy per instance.
        std::optional<MeshKey> mKey;

        /// Whether the device stands its bottom-level structure, as residency last said (`MeshTable::setStanding`):
        /// what lets a static mesh rest once nothing names it, its structure kept for the next take.
        bool mStands = false;

        /// Its place among the meshes that rest (`MeshTable::drop`, `RestQueue`).
        RestPlace<MeshIndex> mRest{};

        std::uint32_t getTriangleCount() const { return mIndices.mCount / 3; }
    };

    /// How many instances a scene places, and how many of those each kind of traversal has to stop
    /// for — kept by the row that changed rather than recounted over the table, and handed on
    /// unchanged to whoever reports them.
    struct InstanceCounts
    {
        std::uint32_t mPlaced = 0;

        /// How many of those traversal has to stop and ask where the holes are, so a material
        /// change that marks half a cell non-opaque shows up before a frame time does. A translucent
        /// instance is stopped for as well and counted here nowhere, since it never ends the ray.
        std::uint32_t mCutout = 0;

        /// How many of them the eye sees through as a layer: a translucent material's, or a placement the game
        /// is fading (`PlacedTraversal::mTranslucent`), a medium aside, which is the puffs'. What says a layer
        /// can stand past the layers' own rays and read what the air sees of the lights (`AIR_LIGHTS`).
        std::uint32_t mSeenThrough = 0;

        /// How many of them the eye meets as water — what says whether a trace needs the sea at
        /// all, and what `HAS_SEA` removes from a room's kernel.
        std::uint32_t mWater = 0;

        /// How many of them are a medium the eye passes through — `Rtx::Material::isMedium` — and
        /// how many add to the frame and cover nothing — `Rtx::Material::isAdditive`. Where either
        /// can be met is `PlacementTable::getPresent`'s, and not a count's.
        std::uint32_t mMedium = 0;
        std::uint32_t mAdditive = 0;

        /// How many are the player's own arms — `InstanceClass::FirstPerson` — and so whether the
        /// eye traces them ahead of the world at all (`VisibilityConstants::mArmsInFrame`).
        std::uint32_t mFirstPerson = 0;

        /// How many wear a normal map or a specular map — `Material::Traversed::mMapped` — and so
        /// whether the trace needs the maps' code at all (`HAS_MAPS`). None in a vanilla scene.
        std::uint32_t mMapped = 0;

        /// How many wear a detail, a decal, a bump or a gloss map — `Material::Traversed::mModMapped` — which a
        /// measured run reports. None in a vanilla scene.
        std::uint32_t mModMapped = 0;

        /// How many wear a relief that spans more than one height — `Material::Traversed::mRelief` —
        /// and so whether the trace needs the march through it at all (`HAS_RELIEF`). None in a scene
        /// with no `_nh` map.
        std::uint32_t mRelief = 0;

        bool operator==(const InstanceCounts&) const = default;
    };

    /// Every count of `InstanceCounts`, for what is done to all of them alike. Beside the fields, and held to them
    /// by their size: a count added to the struct and not here fails the build.
    inline constexpr std::array sInstanceCountFields{
        &InstanceCounts::mPlaced,
        &InstanceCounts::mCutout,
        &InstanceCounts::mSeenThrough,
        &InstanceCounts::mWater,
        &InstanceCounts::mMedium,
        &InstanceCounts::mAdditive,
        &InstanceCounts::mFirstPerson,
        &InstanceCounts::mMapped,
        &InstanceCounts::mModMapped,
        &InstanceCounts::mRelief,
    };
    static_assert(sizeof(InstanceCounts) == sInstanceCountFields.size() * sizeof(std::uint32_t),
        "a count of `InstanceCounts` that `sInstanceCountFields` does not name");

    constexpr InstanceCounts& operator+=(InstanceCounts& sum, const InstanceCounts& more)
    {
        for (const auto field : sInstanceCountFields)
            sum.*field += more.*field;
        return sum;
    }

    /// Takes `less` off `sum`, which holds it: a row's share counted off the table it was counted into.
    constexpr InstanceCounts& operator-=(InstanceCounts& sum, const InstanceCounts& less)
    {
        for (const auto field : sInstanceCountFields)
        {
            assert(sum.*field >= less.*field && "more counted off than was counted in");
            sum.*field -= less.*field;
        }
        return sum;
    }
}
