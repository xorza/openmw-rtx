#include "deformertable.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <type_traits>
#include <variant>

#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/rtx/common/finite.hpp>

namespace Rtx
{
    namespace
    {
        // Word by word rather than one copy of the bytes: `osg::Vec4f` is not trivially copyable
        // as the compiler counts it, and a row is four floats either way.
        void layBone(const Shaders::GpuBone& bone, const std::span<PoseWord> into)
        {
            for (std::size_t row = 0; row < 3; ++row)
            {
                const osg::Vec4f& values = bone.mRows[row];
                into[row] = PoseWord{ { values.x(), values.y(), values.z(), values.w() } };
            }
        }

        Shaders::GpuBone readBone(const std::span<const PoseWord> words)
        {
            Shaders::GpuBone bone;
            for (std::size_t row = 0; row < 3; ++row)
                bone.mRows[row] = osg::Vec4f(
                    words[row].mValues[0], words[row].mValues[1], words[row].mValues[2], words[row].mValues[3]);
            return bone;
        }
    }

    void packRig(
        const Shaders::GpuBone& transform, const std::span<const Shaders::GpuBone> bones, std::vector<PoseWord>& into)
    {
        into.resize(rigPoseWords(static_cast<std::uint32_t>(bones.size())));
        const std::span<PoseWord> words(into);
        layBone(transform, words.first(3));
        for (std::size_t at = 0; at < bones.size(); ++at)
            layBone(bones[at], words.subspan((at + 1) * 3, 3));
    }

    void packWeights(const std::span<const float> weights, std::vector<PoseWord>& into)
    {
        // Zeroed whole and then written, so the padding past the last weight is a value two runs
        // agree on: the compare in `pose` reads the whole run, and the digest hashes it.
        into.assign(morphPoseWords(static_cast<std::uint32_t>(weights.size())), PoseWord{});
        if (!weights.empty())
            std::memcpy(into.data(), weights.data(), weights.size_bytes());
    }

    Shaders::GpuBone boneAt(const std::span<const PoseWord> pose, const std::uint32_t at)
    {
        assert((std::size_t{ at } + 1) * 3 + 3 <= pose.size() && "a bone past the pose");
        return readBone(pose.subspan((std::size_t{ at } + 1) * 3, 3));
    }

    Shaders::GpuBone skinTransformOf(const std::span<const PoseWord> pose)
    {
        assert(pose.size() >= 3 && "a pose with no transform");
        return readBone(pose.first(3));
    }

    float weightAt(const std::span<const PoseWord> pose, const std::uint32_t at)
    {
        assert(std::size_t{ at } / 4 < pose.size() && "a weight past the pose");
        return pose[at / 4].mValues[at % 4];
    }

    Deform kindOf(const Deformer& deformer)
    {
        return std::holds_alternative<Rig>(deformer.mBy) ? Deform::Rig : Deform::Morph;
    }

    std::uint32_t vertexCountOf(const Deformer& deformer)
    {
        if (const Rig* const rig = std::get_if<Rig>(&deformer.mBy))
            return rig->mRuns.mCount;

        const auto& morph = std::get<Morph>(deformer.mBy);
        return morph.mTargets > 0 ? morph.mOffsets.mCount / morph.mTargets : 0;
    }

    std::uint32_t poseWordsOf(const Deformer& deformer)
    {
        if (const Rig* const rig = std::get_if<Rig>(&deformer.mBy))
            return rigPoseWords(rig->mBones);

        return morphPoseWords(std::get<Morph>(deformer.mBy).mTargets);
    }

    DeformerIndex DeformerTable::take(const Deformer& deformer)
    {
        const DeformerIndex index = takeRow(deformer);
        mArrived.addMakingRoom(index);
        return index;
    }

    DeformerIndex DeformerTable::addRig(const RigSpec& rig)
    {
        const std::span<const std::uint32_t> runs = rig.mRuns;
        const std::span<const Shaders::GpuInfluence> influences = rig.mInfluences;

        assert(!runs.empty());
        assert(rig.mBones > 0);
        assert(std::all_of(runs.begin(), runs.end(), [&](std::uint32_t run) {
            return Shaders::runFirst(run) + Shaders::runCount(run) <= influences.size();
        }) && "a run past the influences it was handed");
        assert(std::all_of(influences.begin(), influences.end(), [&](const Shaders::GpuInfluence& influence) {
            return influence.mBone < rig.mBones;
        }) && "an influence naming a bone the rig has not got");

        // A rig with no influence at all still takes a run of one, because a backend addresses the
        // run whether or not it is read. Zeroed rather than left as the last tenant wrote it, so
        // the scene digest, which hashes whole, agrees between two runs.
        const Run words = mRuns.allocate(runs);
        const Run shares = influences.empty() ? mInfluences.allocateZeroed(1) : mInfluences.allocate(influences);

        return take(Deformer{ .mBy = Rig{ .mRuns = words, .mInfluences = shares, .mBones = rig.mBones } });
    }

    DeformerIndex DeformerTable::addMorph(const MorphSpec& morph)
    {
        assert(morph.mTargets > 0 && morph.mOffsets.size() % morph.mTargets == 0 && !morph.mOffsets.empty());
        assert(std::ranges::all_of(morph.mOffsets, [](const osg::Vec3f& offset) { return isFinite(offset); })
            && "a morph offset that is not finite, which the resolver refuses");

        return take(
            Deformer{ .mBy = Morph{ .mOffsets = mOffsets.allocate(morph.mOffsets), .mTargets = morph.mTargets } });
    }

    bool DeformerTable::pose(const DeformedBy& mesh, const std::span<const PoseWord> words)
    {
        const std::span<PoseWord> held
            = mPoses.in(Run{ .mOffset = mesh.mPoseOffset, .mCount = poseWordsOf(rowAt(mesh.mDeformer)) });
        assert(words.size() == held.size() && "a pose written over a run of another length");
        assert(std::ranges::all_of(words, [](const PoseWord& word) {
            return std::ranges::all_of(word.mValues, [](float value) { return std::isfinite(value); });
        }) && "a pose that is not finite, which the resolver holds");

        // Compared rather than trusted, because the walk poses every rig it meets and cannot know
        // which of them the engine animated.
        if (mesh.mPosed && std::equal(words.begin(), words.end(), held.begin()))
            return false;

        std::copy(words.begin(), words.end(), held.begin());
        return true;
    }

    std::span<const PoseWord> DeformerTable::getMeshPose(const DeformedBy& mesh) const
    {
        return getPoses().subspan(mesh.mPoseOffset, poseWordsOf(rowAt(mesh.mDeformer)));
    }

    void DeformerTable::release(const DeformedBy& mesh, const std::uint32_t vertices)
    {
        mBindRuns.release(Run{ .mOffset = mesh.mBindOffset, .mCount = vertices });

        Deformer& deformer = rowAt(mesh.mDeformer);
        mPoses.release(Run{ .mOffset = mesh.mPoseOffset, .mCount = poseWordsOf(deformer) });

        // The deformer goes with its last mesh, and its runs with it. Nothing downstream is told: what a backend
        // holds of a deformer is data at an offset, read by no frame once no mesh names it, and the next one to land
        // in the run is what names it again.
        if (!dropRow(mesh.mDeformer))
            return;

        std::visit(
            [&]<class By>(const By& by) {
                if constexpr (std::is_same_v<By, Rig>)
                {
                    mRuns.release(by.mRuns);
                    mInfluences.release(by.mInfluences);
                }
                else
                    mOffsets.release(by.mOffsets);
            },
            deformer.mBy);
        deformer = Deformer{};
        freeRow(mesh.mDeformer);
        mArrived.remove(mesh.mDeformer);
    }

    DeformedBy DeformerTable::stand(const DeformerIndex deformer, const std::uint32_t vertices)
    {
        assert(vertexCountOf(rowAt(deformer)) == vertices && "a deformer moves exactly the vertices of the mesh on it");

        // A run in the bind table whichever kind it is, because the bind pose is the mesh's vertices and both kinds
        // are computed from them; and a run of words, zeroed.
        holdRow(deformer);
        return DeformedBy{
            .mDeformer = deformer,
            .mBindOffset = mBindRuns.allocate(vertices).mOffset,
            .mPoseOffset = mPoses.allocateZeroed(poseWordsOf(rowAt(deformer))).mOffset,
        };
    }

    void DeformerTable::compact()
    {
        mArrived.compact();
    }

    void DeformerTable::clearArrivals()
    {
        mArrived.clear();
    }
}
