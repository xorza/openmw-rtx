#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <osg/Callback>
#include <osg/Matrix>
#include <osg/Node>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/rtx/containers/runs.hpp>
#include <components/rtx/containers/steadymap.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/released.hpp>

#include "materialresolver.hpp"
#include "meshresolver.hpp"
#include "mirroridentity.hpp"

namespace Rtx
{
    /// The reference roots whose walk met nothing that changes between frames on its own
    /// (`SceneExtractor::Traversal::enter` says what does), under which nothing asks the update traversal for a visit,
    /// and which the world walk passes rather than descends while their face stands. A frozen root's entries are held,
    /// so every sweep it is not walked in keeps them, and nothing in it is read again until it thaws.
    ///
    /// **A root whose face changed stays thawed until a walk after that finds it standing still**, its run kept with no
    /// keys and the face it was last met at. A door the game turns a step a frame would otherwise thaw, freeze again
    /// where it stood and thaw on the next frame: a hold taken and given back on every entry, and a run allocated and
    /// freed, on every frame of the motion.
    class FrozenRoots
    {
    public:
        /// What can change a frozen subtree from outside it, as its root stands: where the root is in the world, the
        /// identity the walk gave it, its state set, its children, by their count and the first of them, and the update
        /// callbacks on it and under it.
        ///
        /// **The identity because an unstamped root's is its place among its siblings**: one taken away before it moves
        /// it, and the root after it into the place, whose drawables would key as the frozen root's held ones.
        ///
        /// **The callbacks because the game hangs a controller deep inside a still root**, and OpenSceneGraph counts it
        /// up the parent chain to the root. A root freezes only where that count is nought, as a controller under a
        /// node the walk's mask rejects is one the walk never met (a `VisController` hides its node from the walk and
        /// shows it again). A cull callback has no count, and is met only by a walk: the one the game hangs,
        /// `Animation::setAlpha`'s, goes on an actor, whose skeleton keeps it walked.
        struct Face
        {
            osg::Matrix mWorld;
            std::size_t mIdentity = 0;
            const osg::StateSet* mStateSet = nullptr;
            const osg::Node* mFirstChild = nullptr;
            std::uint32_t mChildren = 0;
            const osg::Callback* mUpdate = nullptr;
            std::uint32_t mUpdating = 0;

            static Face of(const osg::Node& root, const osg::Matrix& world, std::size_t identity);
        };

        /// A root's face as it was frozen, **its objects held**, so none of them is freed while the face names it and
        /// no new one takes its address: two raw addresses compared equal across a free and kept the root frozen over a
        /// subtree the game had replaced. Held as the identity keys hold what they key on (`mirroridentity.hpp`), and
        /// let go of through `Released`. Compared by address, which every frame a root passes asks. **Only an object it
        /// stops naming is let go of** (`become`): a root the game moves every frame changes no object, and handing its
        /// three to the sink each frame would count references and hand a buffer over every frame.
        struct HeldFace
        {
            osg::Matrix mWorld;
            std::size_t mIdentity = 0;
            osg::ref_ptr<const osg::StateSet> mStateSet;
            osg::ref_ptr<const osg::Node> mFirstChild;
            std::uint32_t mChildren = 0;
            osg::ref_ptr<const osg::Callback> mUpdate;
            std::uint32_t mUpdating = 0;

            /// Names `face` from here on, and lets go of what it named and `face` does not, into
            /// `released`.
            void become(const Face& face, Released& released);

            /// Whether `face` is this one.
            bool shows(const Face& face) const;

            /// Lets go of what it holds, into `released`.
            void release(Released& released);
        };

        /// One placement of a frozen subtree, by what the walk resolved it under: the placement's
        /// identity, the drawable its mesh is keyed on and its material's key, each held until the
        /// subtree thaws. A drawable the mesh resolver refused stands nothing, and only its refusal
        /// is held.
        struct Key
        {
            std::size_t mPlacement = 0;
            const osg::Drawable* mDrawable = nullptr;
            const osg::StateSet* mMaterial = nullptr;
            bool mPlaced = false;
        };

        /// What holds a frozen root's keys: the extractor's maps, handed at each call that takes or
        /// gives a hold, which this holds no reference to.
        struct Holders
        {
            Kept<SteadyMap<std::size_t, Known<PlacementIndex>>>& mPlacements;
            MeshResolver& mMeshes;
            MaterialResolver& mMaterials;

            /// Where what a face or a run let go of is kept until the game's own is released.
            Released& mReleased;
        };

        /// Room for `budget` roots held at once, and for as many first frozen in one walk, made once.
        void reserve(std::size_t budget)
        {
            mFrozen.reserve(budget);
            mArrived.reserve(budget);
        }

        /// `Kept::getPastRoom`, of the roots: the map's growths and the arrivals' together.
        std::uint32_t getPastRoom() const { return mPastRoom; }

        /// Whether `root`, met as `face`, is frozen and still what it froze as: counted into
        /// `stats` as walked and passed where it is, and thawed where it is not, for the walk to
        /// descend into it as any other. `walk` is the world walk's number, which the run is
        /// stamped as met by. A thawed root is walked, and its face kept.
        bool pass(const osg::Node& root, const Face& face, std::uint32_t walk, Holders holders, ExtractionStats& stats);

        /// Starts recording what the world walk resolves under the root it is about to descend into,
        /// from `instances`, the walk's count of them so far.
        void record(std::uint32_t instances);

        /// Notes what the walk resolved, where a root is being recorded.
        void note(const Key& key)
        {
            if (mRecording)
                mRecorded.push_back(key);
        }

        /// Freezes the root being recorded with what it resolved, where `changeable` is false, its
        /// face asks for no update and did not change on this walk: held from here on, through
        /// `holders`. `instances` is the walk's count so far, which the root's own count is taken
        /// from.
        void end(const osg::Node& root, const Face& face, bool changeable, std::uint32_t walk, Holders holders,
            std::uint32_t instances);

        /// Ends a recording a throw left open, so the next walk's root is not recorded inside it.
        void abandon() { mRecording = false; }

        /// Thaws every root the world walk `walk` did not meet — gone from the graph, or masked out —
        /// ahead of the sweep, which would otherwise keep its rows for ever; the root goes to
        /// `Holders::mReleased`. Then files the roots the walk froze for the first time, which wait
        /// apart until here: filed as they froze, a walk that replaced the grid would hold the roots it
        /// left and the ones it met at once, twice the grid, past the room of one.
        void thawUnmet(std::uint32_t walk, Holders holders);

        /// Thaws every root, into `Holders::mReleased`.
        void thawAll(Holders holders);

    private:
        /// One root's run of keys and what it was frozen as.
        struct Frozen
        {
            HeldFace mFace;
            Run mKeys;

            /// What its walk counted, which every walk that passes it counts again.
            std::uint32_t mInstances = 0;

            /// The world walk that last met it, and the one that last found its face changed.
            std::uint32_t mMet = 0;
            std::uint32_t mMoved = 0;

            /// Whether its keys are held and the walk passes it: false while it stands thawed.
            bool mHolding = false;
        };

        /// Stamps `frozen` as met by `walk`, and counts it among the walk's met.
        void meet(Frozen& frozen, std::uint32_t walk);

        /// Gives a frozen subtree's holds back, as the walk that thaws it or a sweep that missed it.
        void thaw(Frozen& frozen, Holders holders);

        /// Thaws `frozen` and lets go of its face and `root` into `Holders::mReleased`: a root the
        /// table forgets.
        void letGo(const osg::ref_ptr<const osg::Node>& root, Frozen& frozen, Holders holders);

        /// By their roots, held so a root the game freed cannot be mistaken for the one built where
        /// it stood; the roots this walk froze that no walk had before, until `thawUnmet` files them;
        /// their keys in one buffer, a run a subtree; and what the root being walked has resolved so
        /// far. Reserved and kept, never freed.
        SteadyMap<osg::ref_ptr<const osg::Node>, Frozen, ByAddress<const osg::Node>, ByAddress<const osg::Node>>
            mFrozen;
        std::vector<std::pair<osg::ref_ptr<const osg::Node>, Frozen>> mArrived;
        RunBuffer<Key> mKeys;
        std::vector<Key> mRecorded;

        /// Whether a root is being recorded, and the instance count its walk began at.
        bool mRecording = false;
        std::uint32_t mRecordedFrom = 0;

        /// How many runs the world walk `mMetBy` met, which `thawUnmet` skips its scan by.
        std::size_t mMet = 0;
        std::uint32_t mMetBy = 0;

        std::uint32_t mPastRoom = 0;
    };
}
