#pragma once

#include <cstdint>
#include <vector>

#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/containers/steadymap.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/mirror/walk/sceneadopter.hpp>
#include <components/rtx/scene/mesh.hpp>

namespace osg
{
    class Drawable;
    class StateSet;
}

namespace Rtx
{
    /// What the frame holds of the models the reader lent it, and what it adopted
    /// them as — the bookkeeping half of the cell ring. The count here is the frame's, and the
    /// reader keeps one of its own, because it lends to cells the frame has not seen yet.
    class CellHolds
    {
    public:
        /// One part of a model as the scene holds it, and what it was adopted under — kept here
        /// rather than read off the model at release, because a world that is detached lets go of
        /// its models before the walk that could release them runs. Raw, because the identity maps
        /// own both for as long as the holds stand.
        struct AdoptedPart
        {
            MeshIndex mMesh = sNoRow;
            MaterialIndex mMaterial = sNoRow;

            const osg::Drawable* mDrawable = nullptr;
            const osg::StateSet* mKey = nullptr;
        };

        /// A model the frame knows of: named by a cell it holds or by one the reader has handed
        /// over and it has not adopted. The frame forgets a model when no cell of either kind
        /// names it.
        struct HeldModel
        {
            PreparedModel* mModel = nullptr;

            /// Empty until the first cell naming the model is adopted.
            std::vector<AdoptedPart> mParts;

            /// Cells that name it, adopted or handed over and waiting.
            std::uint32_t mNamed = 0;

            /// Empties it for the next model, keeping the room its parts grew.
            void reuse() { reuseKeeping(*this, &HeldModel::mParts); }
        };

        /// Room for every model a ring of cells names, made once.
        CellHolds();

        /// The entry for `model`, made where the frame knows of none. Good until the next model
        /// the frame learns of, which may move every entry.
        HeldModel& know(PreparedModel& model);

        /// The entry for a model the frame knows of.
        HeldModel& knownOf(const PreparedModel& model);

        /// Adopts a model's parts into the scene, where a cell first stands it. One hold per part on
        /// the mesh and on the material, which `release` gives back.
        void adoptParts(HeldModel& held, SceneAdopter& into);

        /// Counts one cell of `model` off, and forgets the model where none is left: its parts'
        /// holds go back on the next `releaseParts`.
        void release(PreparedModel& model);

        /// Gives the holds of every part `release` and `forget` let go of back to the walk,
        /// deferred because a release can happen outside one and only the walk can reach the
        /// resolvers. Run at both ends of a walk.
        void releaseParts(SceneAdopter& into);

        /// Lets go of every model, keeping their parts' holds for `releaseParts`. What the reader
        /// lent dies with it, so nothing is given back here.
        void forget();

        /// `Kept::getPastRoom`, of the models.
        std::uint32_t getPastRoom() const { return mPastRoom; }

    private:
        /// By the model, unordered: a sorted run of rows that each own a vector moved every row
        /// after a new model, on the frame a cell lands. Reserved at the budget, so no landing
        /// rehashes it; only `forget` walks it, and in no order it needs.
        SteadyMap<const PreparedModel*, HeldModel> mModels;
        std::uint32_t mPastRoom = 0;

        /// A model's row taken back out is room the next one refills rather than a heap call on
        /// the frame a cell lands.
        Recycled<HeldModel> mSpareModels;

        /// Parts let go of and not yet released to the walk. See `releaseParts`.
        std::vector<AdoptedPart> mReleasing;
    };
}
