#include "placementtable.hpp"

#include <cassert>
#include <span>
#include <vector>

#include <osg/BoundingBox>

namespace Rtx
{
    InstanceCounts PlacementTable::shareOf(const PlacementRow& row)
    {
        const MeshInstance& placed = row.mInstance;
        const Material::Traversed& worn = row.mWorn;
        const PlacedTraversal traversed = worn.placedAt(placed.mOpacity);

        return InstanceCounts{
            .mPlaced = 1,
            .mCutout = traversed.mCutout ? 1u : 0u,
            .mSeenThrough = traversed.mTranslucent && !traversed.mMedium ? 1u : 0u,
            .mWater = worn.mKind == MaterialKind::Water ? 1u : 0u,
            .mMedium = traversed.mMedium ? 1u : 0u,
            .mAdditive = traversed.mAdditive ? 1u : 0u,
            .mFirstPerson = placed.mClass == InstanceClass::FirstPerson ? 1u : 0u,
            .mMapped = worn.mMapped ? 1u : 0u,
            .mModMapped = worn.mModMapped ? 1u : 0u,
            .mRelief = worn.mRelief ? 1u : 0u,
        };
    }

    void PlacementTable::count(const PlacementIndex slot)
    {
        const InstanceCounts share = shareOf(mRows.at(slot));
        mCounts.mPlaced += share.mPlaced;
        mCounts.mCutout += share.mCutout;
        mCounts.mSeenThrough += share.mSeenThrough;
        mCounts.mWater += share.mWater;
        mCounts.mMedium += share.mMedium;
        mCounts.mAdditive += share.mAdditive;
        mCounts.mFirstPerson += share.mFirstPerson;
        mCounts.mMapped += share.mMapped;
        mCounts.mModMapped += share.mModMapped;
        mCounts.mRelief += share.mRelief;

        if (share.mMedium + share.mAdditive > 0)
            mPresent.addMakingRoom(slot);
    }

    void PlacementTable::discount(const PlacementIndex slot)
    {
        const InstanceCounts share = shareOf(mRows.at(slot));
        mCounts.mPlaced -= share.mPlaced;
        mCounts.mCutout -= share.mCutout;
        mCounts.mSeenThrough -= share.mSeenThrough;
        mCounts.mWater -= share.mWater;
        mCounts.mMedium -= share.mMedium;
        mCounts.mAdditive -= share.mAdditive;
        mCounts.mFirstPerson -= share.mFirstPerson;
        mCounts.mMapped -= share.mMapped;
        mCounts.mModMapped -= share.mModMapped;
        mCounts.mRelief -= share.mRelief;

        if (share.mMedium + share.mAdditive > 0)
            mPresent.remove(slot);
    }

    PlacementIndex PlacementTable::add(const MeshInstance& instance, const Material::Traversed& worn)
    {
        // Standing where it is, not arriving from wherever the last tenant left. A reused slot
        // would otherwise inherit a previous transform from something else entirely, and a motion
        // vector built from that points across the frame.
        const PlacementIndex slot = mRows.take(PlacementRow{
            .mInstance = instance,
            .mPrevious = instance.mTransform,
            .mWorn = worn,
        });

        link(slot, instance.mMaterial, mFirstWearing, &PlacementRow::mWearing);
        link(slot, instance.mMesh, mFirstPlacing, &PlacementRow::mPlacing);
        count(slot);

        mMoved.addMakingRoom(slot);
        return slot;
    }

    template <class Key>
    void PlacementTable::link(const PlacementIndex slot, const Key key, RowVector<PlacementIndex, Key>& heads,
        PlacementLinks PlacementRow::* const links)
    {
        if (key == sNoRow)
            return;

        // Grown with the materials or the meshes rather than with the slots, on the arrival that
        // first names a key this high: their table grows on the same frame.
        heads.growTo(key, sNoRow);

        PlacementLinks& at = mRows.at(slot).*links;
        const PlacementIndex first = heads[key];
        at = PlacementLinks{ .mNext = first };
        if (first != sNoRow)
            (mRows.at(first).*links).mPrevious = slot;
        heads[key] = slot;
    }

    template <class Key>
    void PlacementTable::unlink(const PlacementIndex slot, const Key key, RowVector<PlacementIndex, Key>& heads,
        PlacementLinks PlacementRow::* const links)
    {
        if (key == sNoRow)
            return;

        PlacementLinks& at = mRows.at(slot).*links;
        if (at.mPrevious != sNoRow)
            (mRows.at(at.mPrevious).*links).mNext = at.mNext;
        else
            heads[key] = at.mNext;
        if (at.mNext != sNoRow)
            (mRows.at(at.mNext).*links).mPrevious = at.mPrevious;

        at = PlacementLinks{};
    }

    void PlacementTable::rewriteWearing(const MaterialIndex material, const Material::Traversed& worn)
    {
        if (!mFirstWearing.holds(material))
            return;

        for (PlacementIndex slot = mFirstWearing[material]; slot != sNoRow; slot = mRows.at(slot).mWearing.mNext)
        {
            discount(slot);
            mRows.at(slot).mWorn = worn;
            count(slot);
            mMoved.addMakingRoom(slot);
        }
    }

    void PlacementTable::fade(const PlacementIndex slot, const float opacity)
    {
        PlacementRow& row = mRows.at(slot);
        assert(isPlaced(slot) && "a slot nothing stands in");
        assert(row.mInstance.mStander == Stander::Walk && "a fade of a placement the ring stood");

        if (row.mInstance.mOpacity == opacity)
            return;

        // Counted again, because whether a cutout is asked its question turns on the opacity.
        discount(slot);
        row.mInstance.mOpacity = opacity;
        count(slot);

        mMoved.addMakingRoom(slot);
    }

    bool PlacementTable::move(const PlacementIndex slot, const WorldTransform& transform, const Stander by)
    {
        PlacementRow& row = mRows.at(slot);
        assert(isPlaced(slot) && "a slot nothing stands in");
        assert(row.mInstance.mStander == by && "a slot moved by a stander that did not stand it");

        if (row.mInstance.mTransform == transform)
            return false;

        row.mInstance.mTransform = transform;
        mMoved.addMakingRoom(slot);
        return true;
    }

    bool PlacementTable::jump(const PlacementIndex slot, const WorldTransform& transform)
    {
        const bool moved = move(slot, transform, Stander::Walk);

        // **Where it stood is where it stands, whatever the walks before left unsettled**: a slot a walk moved
        // to this very place, with no hand-over between, holds that walk's step as motion until it settles.
        PlacementRow& row = mRows.at(slot);
        if (row.mPrevious != transform)
        {
            row.mPrevious = transform;
            mMoved.addMakingRoom(slot);
        }
        return moved;
    }

    void PlacementTable::drop(const PlacementIndex slot, const Stander by)
    {
        PlacementRow& row = mRows.at(slot);
        assert(isPlaced(slot) && "a slot dropped twice, or one nothing stood in");
        assert(row.mInstance.mStander == by && "a slot dropped by a stander that did not stand it");

        unlink(slot, row.mInstance.mMaterial, mFirstWearing, &PlacementRow::mWearing);
        unlink(slot, row.mInstance.mMesh, mFirstPlacing, &PlacementRow::mPlacing);
        discount(slot);

        // Emptied, so a slot keeps no link and no mesh: nothing reads it until `add` writes it whole.
        row = PlacementRow{};

        mRows.free(slot);
        mMoved.addMakingRoom(slot);
    }

    void PlacementTable::describePresences(RowSpan<const MeshRange, MeshIndex> meshes, const SceneOrigin& origin,
        std::vector<Shaders::GpuPresence>& into) const
    {
        into.clear();
        into.reserve(mPresent.getSlots().size());

        for (const PlacementIndex slot : mPresent.getSlots())
        {
            const PlacementRow& row = mRows.at(slot);
            const MeshInstance& placed = row.mInstance;
            const InstanceCounts share = shareOf(row);

            const osg::BoundingBoxf box = placed.placedBox(meshes[placed.mMesh].mBounds, origin);
            if (!box.valid())
                continue;

            into.push_back(Shaders::GpuPresence{
                .mCentre = box.center(),
                .mRadius = box.radius(),
                .mKinds = (share.mAdditive > 0 ? Shaders::PRESENCE_ADDITIVE : 0u)
                    | (share.mMedium > 0 ? Shaders::PRESENCE_MEDIUM : 0u)
                    | (share.mFirstPerson > 0 ? Shaders::PRESENCE_EVERYWHERE : 0u),
                .mClass = classBit(placed.mClass),
            });
        }
    }

    void PlacementTable::advance()
    {
        // **Only a slot that had motion settles**: one placed, dropped, faded or re-classed where it stood was
        // written whole with no motion, and a rewrite a frame later would recompute its row, two inverses, for
        // nothing.
        mSettled.clear();
        for (const PlacementIndex slot : mMoved.getSlots())
        {
            PlacementRow& row = mRows.at(slot);
            if (row.mPrevious == row.mInstance.mTransform)
                continue;
            row.mPrevious = row.mInstance.mTransform;
            mSettled.addMakingRoom(slot);
        }
        mMoved.clear();
    }
}
