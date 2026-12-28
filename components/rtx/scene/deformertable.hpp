#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <variant>
#include <vector>

#include <osg/Vec3f>

#include <components/rtx/containers/runs.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/skinning.h>

#include "mesh.hpp"
#include "sceneroom.hpp"

namespace Rtx
{
    /// Sixteen bytes, which is what both poses are laid in: a bone is three words and a morph's
    /// weights fill words four at a time, zero-padded past the last. `Shaders::BONE_ALIGN` is why
    /// a word is this wide: a run of bones handed to the kernel claims that alignment of every
    /// address it is built from.
    struct alignas(16) PoseWord
    {
        std::array<float, 4> mValues;

        bool operator==(const PoseWord& other) const = default;
    };

    static_assert(sizeof(PoseWord) == Shaders::BONE_ALIGN, "a pose word is what a bone's reference is aligned to");
    static_assert(sizeof(Shaders::GpuBone) == 3 * sizeof(PoseWord), "a bone is three pose words");

    /// How many words a rig's pose of `bones` takes: three a bone, and three for the skin's own transform ahead of
    /// them (`packRig`).
    constexpr std::uint32_t rigPoseWords(const std::uint32_t bones)
    {
        return (bones + 1) * 3;
    }

    /// How many words a morph's pose of `targets` weights takes: a quarter a weight, rounded up (`packWeights`).
    constexpr std::uint32_t morphPoseWords(const std::uint32_t targets)
    {
        return (targets + 3) / 4;
    }

    /// Lays a rig's pose into `into`, refilled: the skin's transform, then `bones` end to end.
    ///
    /// **The transform apart from the bones**, because `RigGeometry::cull` applies it once, to the
    /// blend of the bones. Composed into each bone it is scaled by the sum of a vertex's weights,
    /// which is not one for a vertex in no group, one on a bone the skeleton lacks, or one whose
    /// file's weights do not sum to one.
    void packRig(
        const Shaders::GpuBone& transform, std::span<const Shaders::GpuBone> bones, std::vector<PoseWord>& into);

    /// Lays `weights` four to a word, the last word zero past the end, into `into`, refilled.
    void packWeights(std::span<const float> weights, std::vector<PoseWord>& into);

    // `boneAt` and `weightAt` are read by the tests and by nothing else.
    /// Bone `at` of a pose laid by `packRig`.
    Shaders::GpuBone boneAt(std::span<const PoseWord> pose, std::uint32_t at);

    /// The skin's transform of a pose laid by `packRig`.
    Shaders::GpuBone skinTransformOf(std::span<const PoseWord> pose);

    /// Weight `at` of a pose laid by `packWeights`.
    float weightAt(std::span<const PoseWord> pose, std::uint32_t at);

    /// A skin: a run word a vertex, and the influences those words name.
    struct Rig
    {
        /// One run word per vertex this rig skins. Never empty for a rig a mesh stands on, because an allocator
        /// hands out no run of nothing, which is why the run is kept rather than the count.
        Run mRuns{};

        /// The influences those runs name. Never empty for a rig a mesh stands on, for the same reason.
        Run mInfluences{};

        /// The bones one pose states.
        std::uint32_t mBones = 0;

        bool operator==(const Rig& other) const = default;
    };

    /// A set of morph targets.
    struct Morph
    {
        /// Every target's offsets, target by target and `vertexCountOf` apiece.
        Run mOffsets{};

        /// The targets one pose weighs, the base's included.
        std::uint32_t mTargets = 0;

        bool operator==(const Morph& other) const = default;
    };

    /// What poses one kind of mesh, a skin or a set of morph targets. Shared by every mesh built from one skin,
    /// because `SceneUtil::RigGeometry` copies keep one `InfluenceData` between them, and by every copy of a face; a
    /// deformer goes with its last mesh, and the slot it leaves is a rig of nothing.
    struct Deformer
    {
        std::variant<Rig, Morph> mBy;

        bool operator==(const Deformer& other) const = default;
    };

    /// Which kind `deformer` is, as a reader names what it met (`Deform`): never `Deform::None`.
    Deform kindOf(const Deformer& deformer);

    /// Vertices `deformer` moves, which every mesh on it must have exactly.
    std::uint32_t vertexCountOf(const Deformer& deformer);

    /// Words one pose of `deformer` takes, which is what every mesh on it is given.
    std::uint32_t poseWordsOf(const Deformer& deformer);

    /// A skin as a mesh arrives with it: the run word per vertex, the influences those words
    /// name, and how many bones a pose has. Spans into the reader's own buffers, good for the
    /// call that adds it.
    struct RigSpec
    {
        std::span<const std::uint32_t> mRuns;
        std::span<const Shaders::GpuInfluence> mInfluences;
        std::uint32_t mBones = 0;

        std::uint32_t getVertexCount() const { return static_cast<std::uint32_t>(mRuns.size()); }
    };

    /// A set of morph targets as a mesh arrives with them: every target's offsets end to end, the
    /// base's included, and how many targets there are.
    struct MorphSpec
    {
        std::span<const osg::Vec3f> mOffsets;
        std::uint32_t mTargets = 0;

        std::uint32_t getVertexCount() const
        {
            return mTargets > 0 ? static_cast<std::uint32_t>(mOffsets.size() / mTargets) : 0;
        }
    };

    /// What poses the meshes that deform: the deformers, and the pose each mesh on one holds.
    /// One type, because a deformer's rows, the runs behind it and the words each mesh was given
    /// have to be released in one order across five allocators. A mesh standing on a deformer is
    /// one hold on its row. Every call takes what the mesh holds of its deformer (`DeformedBy`), because which
    /// deformer poses a mesh is the mesh's own fact. A row's holds are nought only between `addRig` or `addMorph`
    /// and the stand `SceneDesc::addMesh` makes in the same call.
    class DeformerTable : public CountedRows<Deformer, DeformerIndex>
    {
    public:
        /// What poses `mesh`: its deformer's kind, or `Deform::None` for a mesh that stands.
        Deform kindOf(const MeshRange& mesh) const
        {
            return mesh.mDeformed.has_value() ? Rtx::kindOf(rowAt(mesh.mDeformed->mDeformer)) : Deform::None;
        }

        /// Holds the rows and the runs' tables at `room`, so no arrival up to it moves them.
        void reserve(const SceneRoom& room)
        {
            reserveRows(room.mDeformers);
            mRuns.reserve(room.mRigRuns);
            mInfluences.reserve(room.mInfluences);
            mOffsets.reserve(room.mOffsets);
            mPoses.reserve(room.mPoseWords);
        }

        std::span<const std::uint32_t> getRuns() const { return mRuns.getAll(); }
        std::span<const Shaders::GpuInfluence> getInfluences() const { return mInfluences.getAll(); }
        std::span<const osg::Vec3f> getMorphOffsets() const { return mOffsets.getAll(); }
        std::span<const PoseWord> getPoses() const { return mPoses.getAll(); }

        /// Which deformer slots have been written since the last `clearArrivals`, each named once.
        std::span<const DeformerIndex> getArrived() const { return mArrived.getSlots(); }

        /// How many vertices the deforming meshes' bind poses take between them.
        std::uint32_t getBindVertexCount() const { return mBindRuns.getEnd(); }

        /// The pose a mesh holds, in words.
        std::span<const PoseWord> getMeshPose(const DeformedBy& mesh) const;

        /// Settles what `release` took out of the arrivals, so they can be read again.
        /// `SceneDesc::compact` calls it once a sweep's releases are done.
        void compact();

        void clearArrivals();

    private:
        /// The scene adds and poses a deformer, and a mesh stands on and leaves one, so every write
        /// that crosses the two tables is made through them.
        friend class SceneDesc;
        friend class MeshTable;

        /// Copies a skin's runs and influences into the shared tables and returns the rig's index.
        /// The row arrives with nothing on it; `SceneDesc::addMesh` is what calls this, and stands
        /// the first mesh on the row in the same call, because a row no mesh stands on is one
        /// nothing frees.
        DeformerIndex addRig(const RigSpec& rig);

        /// The same for a morph's targets.
        DeformerIndex addMorph(const MorphSpec& morph);

        /// Gives a mesh of `vertices` the runs `deformer`'s kind needs, and counts one more mesh on it. The words
        /// it hands out are zeroed, which a first pose may equal — `DeformedBy::mPosed` says why it counts
        /// regardless.
        DeformedBy stand(DeformerIndex deformer, std::uint32_t vertices);

        /// Writes one mesh's pose, laid as `packRig` or `packWeights` lays it, over the words it
        /// holds. @return whether they differ from the ones it held.
        bool pose(const DeformedBy& mesh, std::span<const PoseWord> words);

        /// Gives back the runs a mesh of `vertices` was stood with: its bind run, its pose run, and its
        /// deformer's where this was the last mesh standing on it.
        void release(const DeformedBy& mesh, std::uint32_t vertices);

        /// Files `deformer` in a slot and among the arrivals.
        DeformerIndex take(const Deformer& deformer);

        /// Unblocked, unlike the bind runs below: a backend reaches each of these by an address
        /// it is handed per dispatch, so nothing here has to keep an address across a growth.
        RunBuffer<std::uint32_t> mRuns;
        RunBuffer<Shaders::GpuInfluence> mInfluences;
        RunBuffer<osg::Vec3f> mOffsets;

        /// Every mesh's pose, in words, whichever kind poses it.
        RunBuffer<PoseWord> mPoses;

        /// Which deformer slots have been written since the last `clearArrivals`. A set, because
        /// a deformer that arrives and is released inside one sweep must leave; `SlotSet` and not
        /// `SlotChanges`, because a deformer's storage is a run in a shared buffer and nothing has
        /// to be told one went.
        SlotSet<DeformerIndex> mArrived;

        /// Where each deforming mesh's vertices sit among the deforming meshes alone, which is what
        /// both a bind table and a pose table are indexed by. Blocked like the scene's own vertices,
        /// because the address handed to a refit covers one allocation.
        RunAllocator mBindRuns{ Shaders::VERTEX_BLOCK };
    };
}
