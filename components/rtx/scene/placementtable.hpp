#pragma once

#include <span>
#include <vector>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/shaders/scene.h>

#include "material.hpp"
#include "mesh.hpp"
#include "sceneorigin.hpp"
#include "sceneroom.hpp"
#include "worldtransform.hpp"

namespace Rtx
{
    /// A slot's place in one list of slots threaded through the table, doubly linked so a drop
    /// leaves it in constant time.
    struct PlacementLinks
    {
        PlacementIndex mNext = sNoRow;
        PlacementIndex mPrevious = sNoRow;
    };

    /// One slot of the table: the placement, and everything the table knows about the slot beside
    /// it. One row and not a row with arrays beside it, so nothing can fall out of step with the
    /// slot it describes.
    struct PlacementRow
    {
        MeshInstance mInstance;

        /// Where the slot stood before the last `advance`, which is what a motion vector is the
        /// difference of.
        WorldTransform mPrevious;

        /// What traversal is told about the material the placement wears, as it stood when the
        /// placement was stood or the material last rewritten. Kept here so a fade, a drop and a
        /// record read one answer without the material table; a material rewrite brings it here
        /// through `rewriteWearing`. Default for a placement wearing nothing.
        Material::Traversed mWorn;

        /// The slots wearing the same material, headed by `PlacementTable::mFirstWearing`, so a
        /// material rewrite reaches its wearers alone.
        PlacementLinks mWearing{};

        /// The slots placing the same mesh, headed by `PlacementTable::mFirstPlacing`, so a
        /// backend that moved a mesh's structure rewrites its placements alone.
        PlacementLinks mPlacing{};
    };

    /// Where every mesh stands, where it stood, what each counts as and which rows a backend has
    /// to write again. A slot is never moved and never closed up, because a hit reads its slot
    /// index back. The two change lists are the whole of what a backend rewrites: a world is tens
    /// of thousands of placements and a frame changes hundreds. An arrival takes the lowest free
    /// slot and never the last one freed, because the order a sweep drops slots in is a hash of node
    /// addresses, which would lay one run's arrivals out another way in the next. The trace's draws
    /// and its tie between coincident sheets read `MeshInstance::mKey`, not the slot.
    ///
    /// **The counts are kept here, by the row that changed.** What a placement counts as is decided
    /// by its material's traversal facts, its class and its opacity, all of which this table is the
    /// last to see; a backend that recounted from the rows it was handed needed a second flag per
    /// row to take a departed row's share back.
    class PlacementTable
    {
    public:
        /// Room for `room`'s placements in the rows and the sets beside them, and for its meshes and
        /// materials in the lists keyed on them, so no arrival up to the room moves a row.
        void reserve(const SceneRoom& room)
        {
            mRows.reserve(room.mPlacements);
            mMoved.reserve(room.mPlacements);
            mSettled.reserve(room.mPlacements);
            mPresent.reserve(room.mPlacements);
            mFirstWearing.reserve(room.mMaterials);
            mFirstPlacing.reserve(room.mMeshes);
        }

        /// Fades the placement in `slot`. Separate from `move`, because an actor fading on the spot
        /// has not moved; a fade that changed the number joins `getMoved` all the same, as a row to
        /// rewrite that carries no motion. The walk's alone: the ring stands and drops, and never
        /// fades.
        void fade(PlacementIndex slot, float opacity);

        /// Moves the placement in `slot`, and says whether that changed anything. A transform equal
        /// to the one already there writes nothing, which is the ordinary case. Its stander's alone,
        /// as `drop` is: the walk's for what the graph moved, the ring's for a billboard it turns.
        bool move(PlacementIndex slot, const WorldTransform& transform, Stander by);

        /// Puts the placement in `slot` at `transform` as though it had always stood there: no
        /// motion, so a history at its new pixels is the old place's and is refused. What the game
        /// put somewhere else in one step — a door, a teleport — and not what walked there. The
        /// walk's alone: the ring stands nothing the game jumps.
        bool jump(PlacementIndex slot, const WorldTransform& transform);

        /// Says every row wearing `material` now wears `worn` and has to be written again — the
        /// material changed what traversal is told about the surfaces standing on it. A list per
        /// material is threaded through the slots, so a fade crossing opaque costs its own
        /// placements rather than a walk of the world's.
        void rewriteWearing(MaterialIndex material, const Material::Traversed& worn);

        /// Calls `visit` with every slot placing `mesh`, newest first. The placements of that mesh
        /// and no other, which is what a backend whose structure for it moved rewrites: a walk of
        /// every row was a cache miss a row, on every placement that compacted anything.
        template <class Visit>
        void forEachPlacing(const MeshIndex mesh, Visit&& visit) const
        {
            if (!mFirstPlacing.holds(mesh))
                return;

            for (PlacementIndex slot = mFirstPlacing[mesh]; slot != sNoRow; slot = mRows.at(slot).mPlacing.mNext)
                visit(slot);
        }

        /// Ends a placement a backend took: what moved becomes where things were. Costs what moved
        /// and not what stands. What had motion becomes `getSettled`, and `getMoved` starts empty —
        /// so only after a backend has read both, because a slot that leaves the lists unread is a
        /// row no copy of the tables is ever told about.
        void advance();

        /// Every slot, standing or empty, in slot order. `isPlaced` tells them apart.
        RowSpan<const PlacementRow, PlacementIndex> getRows() const { return mRows.getRows(); }

        /// Whether `slot` holds a placement. A dropped placement leaves its slot behind rather than
        /// closing the gap, because the slot index is what a hit reads back; the free list says
        /// which, and nothing in the row does.
        bool isPlaced(PlacementIndex slot) const { return mRows.isLive(slot); }

        /// Calls `visit` with every slot that holds a placement and its row, in slot order.
        template <class Visit>
        void forEachPlaced(Visit&& visit) const
        {
            const RowSpan<const PlacementRow, PlacementIndex> rows = mRows.getRows();
            for (const PlacementIndex slot : everyRow<PlacementIndex>(rows.size()))
                if (mRows.isLive(slot))
                    visit(slot, rows[slot]);
        }

        /// How many slots hold a placement and how many of those each kind of traversal has to
        /// stop for, as the rows stand now.
        const InstanceCounts& getCounts() const { return mCounts; }

        /// The slots whose row changed since the last `advance`: placed, moved, faded, dropped, or
        /// wearing a material that changed what traversal is told. Each slot once.
        std::span<const PlacementIndex> getMoved() const { return mMoved.getSlots(); }

        /// Whether `slot` is in `getMoved`.
        bool isMoved(PlacementIndex slot) const { return mMoved.has(slot); }

        /// The slots the last `advance` caught up, whose motion is now still — the other half of
        /// what a backend rewrites, or last frame's motion would stay in the row for ever.
        std::span<const PlacementIndex> getSettled() const { return mSettled.getSlots(); }

        /// The standing slots a walk along the eye's ray looks for — a medium or an additive
        /// surface, `InstanceCounts::mMedium` and `mAdditive` — kept as the counts are, by the row
        /// that changed.
        std::span<const PlacementIndex> getPresent() const { return mPresent.getSlots(); }

        /// Where each of `getPresent`'s placements can be met, as a sphere about the box of its
        /// mesh carried through its transform, into `into`: cleared, then one row a slot whose mesh
        /// has a box. A mesh with none has no vertices yet; the spheres are described again at every
        /// placement, so the box is read once it arrives.
        /// @param meshes the scene's, whose boxes a placement names.
        /// @param origin the scene's, which the spheres are described about.
        void describePresences(RowSpan<const MeshRange, MeshIndex> meshes, const SceneOrigin& origin,
            std::vector<Shaders::GpuPresence>& into) const;

        /// Settles what a drop took out of `getPresent`, so it can be read.
        void compact() { mPresent.compact(); }

    private:
        /// The two ways in and out, `SceneDesc::addInstance` and `SceneDesc::dropInstance`, which
        /// hold and give back the placement's mesh and material around them.
        friend class SceneDesc;

        /// Puts `instance` in a free slot, or in a new one, and returns it.
        PlacementIndex add(const MeshInstance& instance, const Material::Traversed& worn);

        /// Empties `slot`. Its index is not reused until the next `add` asks for one. The slot
        /// joins `getMoved`: a backend has to write its row inactive, or the structure goes on
        /// tracing what stood there.
        ///
        /// @param by who is dropping it, which must be who stood it — `Stander`.
        void drop(PlacementIndex slot, Stander by);

        /// What a standing row counts as — one placed, and one of each figure its material and its
        /// class put it in. The traversal figures are `PlacedTraversal`'s, which `InstanceRecord`'s
        /// flags read too, so a row is counted as what traversal is told it is.
        static InstanceCounts shareOf(const PlacementRow& row);

        /// Adds the row's share to the counts, and takes it back again. The row is read both
        /// times: every change to what it counts as takes it out first and puts it back after.
        void count(PlacementIndex slot);
        void discount(PlacementIndex slot);

        /// Puts `slot` at the head of the list `heads` keeps for `key` and threads through `links`,
        /// and takes it out again. Nothing for a key of `sNoRow`, which is a placement wearing no
        /// material.
        template <class Key>
        void link(
            PlacementIndex slot, Key key, RowVector<PlacementIndex, Key>& heads, PlacementLinks PlacementRow::* links);
        template <class Key>
        void unlink(
            PlacementIndex slot, Key key, RowVector<PlacementIndex, Key>& heads, PlacementLinks PlacementRow::* links);

        SlotRows<PlacementRow, PlacementIndex> mRows;

        /// The newest placement wearing each material, and the newest placing each mesh,
        /// `sNoRow` where none does. Parallel to the materials and the meshes, and grown with
        /// them.
        RowVector<PlacementIndex, MaterialIndex> mFirstWearing;
        RowVector<PlacementIndex, MeshIndex> mFirstPlacing;

        /// Each slot once, however many of the facts about it changed: a slot named twice is its
        /// record made, a four-by-four inverse and a row in both device tables, twice.
        SlotSet<PlacementIndex> mMoved;
        SlotSet<PlacementIndex> mSettled;

        InstanceCounts mCounts;

        SlotSet<PlacementIndex> mPresent;
    };
}
