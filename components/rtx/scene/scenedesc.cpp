#include "scenedesc.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

#include <osg/Image>
#include <osg/Vec3f>

#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/vfs/pathutil.hpp>

#include "light.hpp"

namespace Rtx
{
    SceneDesc::SceneDesc(SceneIdentities& identities)
        : mIdentity(identities)
    {
    }

    SceneDesc::SceneDesc(SceneIdentities& identities, const SceneRoom& room)
        : mIdentity(identities)
        , mRoom(room)
    {
        mMeshes.reserve(room);
        mMaterials.reserve(room);
        mTextures.reserve(room);
        mDeformers.reserve(room);
        mPlacements.reserve(room);
    }

    MeshIndex SceneDesc::addMesh(const PackedMesh& mesh)
    {
        if (const MeshIndex known = mMeshes.find(mesh.mKey); known != sNoRow)
            return known;
        return mMeshes.add(mDeformers, mesh);
    }

    MeshIndex SceneDesc::addMesh(const PackedMesh& mesh, const DeformerIndex deformer)
    {
        assert(deformer != sNoRow && "a static mesh added on a deformer");
        return mMeshes.add(mDeformers, mesh, deformer);
    }

    Result<void, std::string> SceneDesc::checkPoses(const std::uint32_t posed, const std::size_t vertices)
    {
        if (posed != vertices)
            return Err{ "it has " + std::to_string(vertices) + " vertices on a rig or morph of "
                + std::to_string(posed) };

        return {};
    }

    DeformedMesh SceneDesc::addMesh(const PackedMesh& mesh, const RigSpec& rig)
    {
        assert(checkPoses(rig.getVertexCount(), mesh.mPositions.size()).isOk() && "a rig that does not pose its mesh");

        const DeformerIndex deformer = mDeformers.addRig(rig);
        return DeformedMesh{
            .mMesh = mMeshes.add(mDeformers, mesh, deformer),
            .mDeformer = deformer,
        };
    }

    DeformedMesh SceneDesc::addMesh(const PackedMesh& mesh, const MorphSpec& morph)
    {
        assert(
            checkPoses(morph.getVertexCount(), mesh.mPositions.size()).isOk() && "targets that do not pose their mesh");

        const DeformerIndex deformer = mDeformers.addMorph(morph);
        return DeformedMesh{
            .mMesh = mMeshes.add(mDeformers, mesh, deformer),
            .mDeformer = deformer,
        };
    }

    MaterialIndex SceneDesc::addMaterial(const Material& material)
    {
        return mMaterials.add(mTextures, material);
    }

    void SceneDesc::pose(MeshIndex mesh, std::span<const PoseWord> words, const osg::BoundingBoxf& bounds)
    {
        assert(mesh.at() < mMeshes.size());
        const std::optional<DeformedBy>& deformed = mMeshes.getRows()[mesh].mDeformed;
        assert(deformed.has_value() && "a pose for a mesh nothing deforms");
        if (mDeformers.pose(*deformed, words))
            mMeshes.notePosed(mesh, bounds);
    }

    void SceneDesc::setMaterial(MaterialIndex material, const Material& what)
    {
        if (!mMaterials.set(mTextures, material, what))
            return;

        mPlacements.rewriteWearing(material, what.getTraversed());
    }

    void SceneDesc::setFrames(const MaterialIndex material, const std::span<const MaterialFrame> frames)
    {
        mMaterials.setFrames(mTextures, material, frames);
    }

    void SceneDesc::addLight(const Light& light)
    {
        mTurn.expect(Turn::Open, Turn::Walked);
        mLights.push_back(light);
    }

    void SceneDesc::addEmitter(std::span<const Sprite> sprites, const EmitterSpec& spec)
    {
        const float width = spec.mWidth;
        mTurn.expect(Turn::Open, Turn::Walked);
        if (sprites.empty())
            return;

        // A quad's reach is its own diagonal: a rain streak ten times as tall as it is wide would
        // be cut off by a sphere measured on the width.
        const auto spanOf = [width](const Sprite& sprite) {
            assert((width > 0.0f) == (sprite.mAxis.length2() > 0.0f)
                && "an emitter and its sprites disagree about whether the quads hang in the world");

            return width > 0.0f ? std::sqrt(sprite.mAxis.length2() + width * width) : 1.0f;
        };

        // The centre of the sprites' own bounding box rather than their mean, and the reach measured
        // off it: a plume is a handful of parcels strung along one axis, and a mean sits where most
        // of them happen to be at this instant rather than where the extent is.
        osg::BoundingBoxf box;
        for (const Sprite& sprite : sprites)
        {
            const float rim = sprite.mRadius * spanOf(sprite);
            box.expandBy(sprite.mPosition - osg::Vec3f(rim, rim, rim));
            box.expandBy(sprite.mPosition + osg::Vec3f(rim, rim, rim));
        }

        const osg::Vec3f centre = box.center();
        float reach = 0.0f;
        for (const Sprite& sprite : sprites)
            reach = std::max(reach, (sprite.mPosition - centre).length() + sprite.mRadius * spanOf(sprite));

        // Each sprite names the emitter that placed it as it is copied in: this is the one place
        // that knows, and a tile's list is sprites that have to say when their run changed.
        const auto emitter = static_cast<std::uint32_t>(mEmitters.size());
        mEmitters.push_back(SpriteEmitter{
            .mCentre = centre,
            .mReach = reach,
            .mFirst = static_cast<std::uint32_t>(mSprites.size()),
            .mCount = static_cast<std::uint32_t>(sprites.size()),
            .mTexture = spec.mTexture.at(),
            .mFlags = (spec.mBlend != BlendKind::Over ? Shaders::EMITTER_ADDITIVE : 0u)
                | (spec.mBlend == BlendKind::AddWhole ? Shaders::EMITTER_ADD_WHOLE : 0u)
                | (spec.mFalls ? Shaders::EMITTER_FALLS : 0u)
                | (spec.mFirstPerson ? Shaders::EMITTER_FIRST_PERSON : 0u),
            .mWidth = width,
            .mLighting = spec.mLighting.at(),
        });

        for (const Sprite& sprite : sprites)
        {
            Sprite& placed = mSprites.emplace_back(sprite);
            placed.mEmitter = emitter;
        }
    }

    PlacementIndex SceneDesc::addInstance(const MeshInstance& instance)
    {
        assert(instance.mMesh.at() < mMeshes.size() && mMeshes.isLive(instance.mMesh)
            && "a placement of a mesh nothing holds");
        assert((instance.mMaterial == sNoRow || mMaterials.isLive(instance.mMaterial))
            && "a placement wearing a material nothing holds");

        // A plain opaque surface where the instance carries no material, which the untextured
        // test scenes place.
        const Material::Traversed worn = instance.mMaterial == sNoRow
            ? Material::Traversed{}
            : mMaterials.getRows()[instance.mMaterial].getTraversed();

        mMeshes.hold(instance.mMesh, instance.mTier);
        if (instance.mMaterial != sNoRow)
        {
            mMaterials.hold(mTextures, instance.mMaterial, instance.mTier);

            // **The walk's placements ask the finest footprint**: they are the active grid's, which stand whole
            // (`docs/architecture.md`, "A texture stands from the level its nearest user asks"). The ring asks by
            // its cells' distance (`askMaterial`).
            if (instance.mStander == Stander::Walk)
                mMaterials.ask(mTextures, instance.mMaterial, 0);
        }

        return mPlacements.add(instance, worn);
    }

    void SceneDesc::dropInstance(const PlacementIndex slot, const Stander by)
    {
        const MeshInstance stood = mPlacements.getRows()[slot].mInstance;
        mPlacements.drop(slot, by);

        mMeshes.drop(mDeformers, stood.mMesh, stood.mTier);
        if (stood.mMaterial != sNoRow)
        {
            if (stood.mStander == Stander::Walk)
                mMaterials.unask(mTextures, stood.mMaterial, 0);
            mMaterials.drop(mTextures, stood.mMaterial, stood.mTier);
        }
    }

    MeshHold SceneDesc::holdMesh(const MeshIndex mesh, const HoldTier tier)
    {
        mMeshes.hold(mesh, tier);
        return MeshHold(mesh, tier);
    }

    MaterialHold SceneDesc::holdMaterial(const MaterialIndex material, const HoldTier tier)
    {
        mMaterials.hold(mTextures, material, tier);
        return MaterialHold(material, tier);
    }

    TextureHold SceneDesc::holdTexture(const TextureIndex texture, const HoldTier tier)
    {
        mTextures.hold(texture, tier);
        return TextureHold(texture, tier);
    }

    void SceneDesc::drop(MeshHold&& hold)
    {
        const HoldTier tier = hold.getTier();
        if (!hold.empty())
            mMeshes.drop(mDeformers, hold.release(), tier);
    }

    void SceneDesc::drop(MaterialHold&& hold)
    {
        const HoldTier tier = hold.getTier();
        if (!hold.empty())
            mMaterials.drop(mTextures, hold.release(), tier);
    }

    void SceneDesc::drop(TextureHold&& hold)
    {
        const HoldTier tier = hold.getTier();
        if (!hold.empty())
            mTextures.drop(hold.release(), tier);
    }

    void SceneDesc::drop(std::vector<ReadingHold>& holds)
    {
        for (ReadingHold& hold : holds)
            drop(std::move(hold));
        holds.clear();
    }

    TextureHold SceneDesc::takeTexture(const HoldTier tier, const VFS::Path::NormalizedView path,
        const osg::Image& image, const TextureWrap wrap, const TextureEncoding encoding,
        const osg::Image* const partner)
    {
        return TextureHold(mTextures.take(tier, path, image, wrap, encoding, partner), tier);
    }

    ReadingHold SceneDesc::takeReading(
        const VFS::Path::NormalizedView path, const osg::Image& image, const TextureWrap wrap)
    {
        const TextureIndex slot = mTextures.take(HoldTier::Forced, path, image, wrap);
        mTextures.ask(slot, 0);
        return ReadingHold(slot, HoldTier::Forced);
    }

    ReadingHold SceneDesc::holdReading(const TextureIndex texture)
    {
        mTextures.hold(texture, HoldTier::Forced);
        mTextures.ask(texture, 0);
        return ReadingHold(texture, HoldTier::Forced);
    }

    void SceneDesc::drop(ReadingHold&& hold)
    {
        if (hold.empty())
            return;

        const HoldTier tier = hold.getTier();
        const TextureIndex texture = hold.release();
        mTextures.unask(texture, 0);
        mTextures.drop(texture, tier);
    }

    bool SceneDesc::isConsistent() const
    {
        for (const MeshIndex slot : everyRow<MeshIndex>(mMeshes.size()))
            if (mMeshes.isLive(slot) && mMeshes.getHolds(slot) == 0 && !mMeshes.getRows()[slot].mRest.mResting)
                return false;

        for (const MaterialIndex slot : everyRow<MaterialIndex>(mMaterials.size()))
            if (mMaterials.isLive(slot) && mMaterials.getHolds(slot) == 0)
                return false;

        for (const TextureIndex slot : everyRow<TextureIndex>(mTextures.getRows().size()))
            if (mTextures.isLive(slot) && mTextures.getHolds(slot) == 0 && !mTextures.getRows()[slot].mRest.mResting)
                return false;

        for (const DeformerIndex slot : everyRow<DeformerIndex>(mDeformers.getRows().size()))
            if (mDeformers.isLive(slot) && mDeformers.getHolds(slot) == 0)
                return false;

        return true;
    }

    bool SceneDesc::isEmpty() const
    {
        return mMeshes.getLiveCount() == mMeshes.getResting().getCount() && mMaterials.getLiveCount() == 0
            && mTextures.getLiveCount() == mTextures.getResting().getCount() && mDeformers.getLiveCount() == 0
            && mPlacements.getCounts().mPlaced == 0;
    }

    void SceneDesc::noteWalked()
    {
        mTurn.step(Turn::Walked, Turn::Open, Turn::Walked);
    }

    void SceneDesc::noteSwept()
    {
        // A sweep of a scene nothing walked since the last clear or the last hand-over — a world
        // detached, a second sweep — settles nothing and moves nothing.
        if (mTurn.get() == Turn::Walked)
            mTurn.step(Turn::Open, Turn::Walked);
    }

    void SceneDesc::orderLights()
    {
        // From open or handed, and never from walked: a scene handed over twice between clears is
        // handed the same lists twice, which is what a picture asked for again is, and a scene
        // built by hand was never walked. What may not come between is an addition, and what may
        // not come before is a walk whose sweep has not run.
        mTurn.step(Turn::Handed, Turn::Open, Turn::Handed);

        // A total order, so that two lights the walk could hand over either way round come out the
        // same way round every time. Tied and not built, because a tuple of references copies
        // nothing over thousands of comparisons.
        std::sort(mLights.begin(), mLights.end(), [](const Light& a, const Light& b) {
            return std::tie(
                       a.mPosition, a.mIntensity, a.mReach, a.mSourceRadius, a.mShadowRadius, a.mClearance, a.mTraits)
                < std::tie(
                    b.mPosition, b.mIntensity, b.mReach, b.mSourceRadius, b.mShadowRadius, b.mClearance, b.mTraits);
        });
    }

    void SceneDesc::clearPlacement()
    {
        // A walked scene stays walked: the lists go, the sweep is still owed.
        if (mTurn.get() != Turn::Walked)
            mTurn.step(Turn::Open, Turn::Open, Turn::Handed);

        mLights.clear();

        mMeshes.clearDeformed();
        mSprites.clear();
        mEmitters.clear();
        mRipples.clear();
    }

    void SceneDesc::setOrigin(const SceneOrigin& origin)
    {
        assert(mLights.empty() && "an origin named over lamps described about the one before");
        assert(mSprites.empty() && "an origin named over sprites described about the one before");
        assert(mEmitters.empty() && "an origin named over emitters described about the one before");
        mOrigin = origin;
    }

    void SceneDesc::compact()
    {
        mMeshes.compact();
        mTextures.compact();
        mDeformers.compact();
        mPlacements.compact();
    }

    namespace
    {
        /// Residency's word on one row of a table that rests: a resting row the device stops standing is released.
        template <class Table, class I, class Release>
        void standRow(Table& table, const I row, const bool stands, Release&& release)
        {
            table.setStanding(row, stands);
            if (!stands && table.getRows()[row].mRest.mResting)
                release(row);
        }

        /// Releases every row of `table` that rests, and says the device stands none of the rest.
        template <class Table, class Release>
        void standNoRow(Table& table, Release&& release)
        {
            table.settleResting();
            while (table.getResting().first() != sNoRow)
                release(table.getResting().first());
            table.standNothing();
        }

        /// Releases the rows of `table` that have rested longest, of those `oldest` answers, while more of its live
        /// rows rest than are held and `most` were not yet released.
        template <class Table, class Oldest, class Release>
        void boundRestingOf(Table& table, const std::size_t most, Oldest&& oldest, Release&& release)
        {
            for (std::size_t freed = 0; freed < most; ++freed)
            {
                const std::size_t resting = table.getResting().getCount();
                if (resting <= table.getLiveCount() - resting)
                    return;
                const auto row = oldest();
                if (row == sNoRow)
                    return;
                release(row);
            }
        }
    }

    void SceneDesc::standTexture(const TextureIndex texture, const bool stands)
    {
        standRow(mTextures, texture, stands, [&](const TextureIndex row) { mTextures.release(row); });
    }

    void SceneDesc::standMesh(const MeshIndex mesh, const bool stands)
    {
        standRow(mMeshes, mesh, stands, [&](const MeshIndex row) { mMeshes.release(mDeformers, row); });
    }

    void SceneDesc::standNothing()
    {
        standNoRow(mMeshes, [&](const MeshIndex row) { mMeshes.release(mDeformers, row); });
        standNoRow(mTextures, [&](const TextureIndex row) { mTextures.release(row); });
    }

    void SceneDesc::boundResting()
    {
        boundRestingOf(
            mMeshes, sRestingReleasedMost, [&] { return mMeshes.oldestResting([](const MeshRange&) { return true; }); },
            [&](const MeshIndex row) { mMeshes.release(mDeformers, row); });

        // A file a sprite's light bake is made from stays while the bake does (`TextureTable::releaseOldest`).
        boundRestingOf(
            mTextures, sRestingReleasedMost, [&] { return mTextures.oldestReleasable(); },
            [&](const TextureIndex row) { mTextures.release(row); });
    }

    void SceneDesc::clearArrivals()
    {
        mMeshes.clearArrivals();
        mTextures.clearArrivals();
        mMaterials.clearArrivals();
        mDeformers.clearArrivals();
    }

    std::span<const PoseWord> SceneDesc::getMeshPose(const MeshIndex mesh) const
    {
        const std::optional<DeformedBy>& deformed = mMeshes.getRows()[mesh].mDeformed;
        assert(deformed.has_value() && "the pose of a mesh nothing deforms");
        return mDeformers.getMeshPose(*deformed);
    }

    osg::BoundingBoxf SceneDesc::getContentBoundsWithin(const osg::BoundingBoxf& region) const
    {
        osg::BoundingBoxf bounds;
        mPlacements.forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
            // What the row keeps of its material, which an instance with none holds as a surface:
            // not a backdrop — the untextured test scenes place those, and a caller framing one
            // means to see it.
            if (row.mWorn.mKind == MaterialKind::Water)
                return;

            const MeshInstance& instance = row.mInstance;
            const osg::BoundingBoxf box = instance.placedBox(mMeshes.getRows()[instance.mMesh].mBounds, mOrigin);
            if (!box.valid() || !box.intersects(region))
                return;

            // The part inside, so a chunk straddling the edge contributes where it overlaps rather
            // than dragging the answer out by its whole width.
            bounds.expandBy(osg::BoundingBoxf(std::max(box.xMin(), region.xMin()), std::max(box.yMin(), region.yMin()),
                std::max(box.zMin(), region.zMin()), std::min(box.xMax(), region.xMax()),
                std::min(box.yMax(), region.yMax()), std::min(box.zMax(), region.zMax())));
        });

        return bounds;
    }
}
