#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <osg/Matrix>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/ref_ptr>

#include <components/misc/result.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/mirror/reading/flipbook.hpp>
#include <components/rtx/mirror/reading/materialreading.hpp>
#include <components/rtx/mirror/reading/meshreader.hpp>
#include <components/rtx/mirror/reading/nodekind.hpp>
#include <components/rtx/mirror/reading/shading.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>

#include "modelmaterials.hpp"
#include "nightday.hpp"
#include "preparedmodel.hpp"

namespace osg
{
    class Drawable;
    class StateSet;
    class Transform;
}

namespace Rtx
{
    /// A read-only walk over a model as the loader built it, into a `PreparedModel`, for a thread that is not the
    /// frame's. Not `SceneExtractor::Traversal`, because that one steps sequences and runs controllers, and a template
    /// is shared with every clone and the preloader, so a walk from another thread may write nothing into it.
    /// `SceneUtil::CopyOp` shares the drawables, state sets and transforms, so a mesh read here is the mesh the frame's
    /// walk finds under the clone. A sequence is walked at the frame it stands on, an LOD at its nearest level:
    /// `descendInWorld` is the rule both walks share. **Save a `NightDaySwitch`, whose every branch is read**, each
    /// part marked with the modes it is shown in: the game sets a clone's switch by the hour, and nothing sets the
    /// template's. One a thread.
    class TemplateWalk final : public osg::NodeVisitor
    {
    public:
        /// The version of what a walk reads of a model and asks the passes of it, which the content's preparation
        /// files its manifest under (`ContentPreparation::signatureOf`): a walk that reads otherwise is every model
        /// walked again. Held by `RtxTemplateWalkTest.aWalksKeysAreItsVersions`, which a change to the keys a walk
        /// files fails until this moves.
        static constexpr std::uint32_t sVersion = 3;

        /// @param above the state set every reference of the world stands under (`CellWorld::mAbove`), or null for
        ///        none: the first link of every chain this reads, so a part is described and keyed as the frame's walk
        ///        finds its clone. Read on this walk's thread, so nothing may write it while this stands.
        explicit TemplateWalk(const osg::StateSet* above);

        /// Walks `root` and appends one part to `into` for every drawable under it that holds a triangle, with its
        /// arrays appended to the model's buffers. A drawable this cannot take is left out and the model stands without
        /// it, as the frame's walk stands a model without a drawable it refuses; the first one's reason is
        /// `PreparedModel::mRefused`.
        ///
        /// @param mask which nodes the walk may descend into: the same `osg` traversal mask the frame's walk carries.
        /// @param content what this thread computes from the content, which its owner holds and hands each read, as
        ///        the frame's walks are handed theirs.
        void read(const osg::Node& root, osg::Node::NodeMask mask, PreparedModel& into, ThreadContent& content);

        /// Walks `root` as `read` does and appends to `into` the material of every drawable it would read a part of,
        /// each chain of state sets once, none for a drawable under no state set, and none of the meshes: what a
        /// model's textures are known by before anything places it (`ModelMaterials`).
        void readMaterials(
            const osg::Node& root, osg::Node::NodeMask mask, ModelMaterials& into, ThreadContent& content);

        void apply(osg::Node& node) override;
        void apply(osg::Transform& node) override;
        void apply(osg::Drawable& drawable) override;

    private:
        /// Descends into the children of `node` that are in the world, running no clock on the way,
        /// and into every branch of a day-night switch.
        void descend(osg::Node& node);

        /// Puts `stateSet`, `node`'s own, at the near end of the chain, with the fade resolved through it and the
        /// flipbooks `node`'s controllers turn it through.
        void pushShading(osg::Node& node, const osg::StateSet& stateSet);

        /// Takes the chain back to `links` state sets, with the flipbooks of those it drops.
        void popShading(std::size_t links);

        /// The maps of `reading` the chain's flipbooks turn, appended to `into`, and the run they are.
        Run takeFlipped(const MaterialReading& reading, std::vector<FlippedMap>& into) const;

        /// Walks `root` under `mask`, the state above first in force, taking each drawable into `mInto`.
        void walk(const osg::Node& root, osg::Node::NodeMask mask, ThreadContent& content);

        /// Appends the material of the drawable the walk is standing at to `into`, where its chain is one no
        /// drawable before it stood under.
        void takeMaterial(const osg::Drawable& drawable, ModelMaterials& into);

        /// Reads the drawable the walk is standing at into a part of `into`, under the state sets
        /// in force at it.
        void take(const osg::Drawable& drawable, PreparedModel& into);

        /// What the walk in progress fills, a model's parts or its materials alone, and null between walks: one
        /// member, so a walk a throw ended leaves the next nothing of the other kind to fill.
        std::variant<PreparedModel*, ModelMaterials*> mInto;

        /// What the read under way computes with, handed at `read`.
        ThreadContent* mContent = nullptr;
        MeshReader mMeshes;

        /// This thread's own classifier: `NodeKinds` is written on a miss.
        NodeKinds mKinds;

        /// The local-to-template of the node being visited. Accumulated in the width
        /// `computeLocalToWorldMatrix` works in, and narrowed where a drawable is handed over, as
        /// the frame's walk narrows it.
        osg::Matrix mHere;

        /// The billboards above the node being visited, outermost first, and its local-to-frame below the innermost of
        /// them, or to the template's where there is none: what a part under a billboard is turned by
        /// (`PreparedPart::mTurns`). The path's own, refilled by every walk.
        std::vector<PreparedTurn> mTurnPath;
        osg::Matrix mSinceTurn;

        /// The modes the day-night switches above where the walk is standing show it in.
        NightDayModes mModes;

        /// The state sets in force where the walk is standing, nearest last. Kept across walks and
        /// refilled, because a model is hundreds of drawables and the thread reads thousands.
        std::vector<Shading> mShading;

        /// The flipbooks of the controllers on the nodes whose state sets are in force, a run a link
        /// (`Shading::mFlipbooks`), and this thread's own finder of them. Read and never run: **a model at rest
        /// holds its flipbooks' every frame**, since what stands it ahead of its cell is there for the walk that
        /// meets it under its clock.
        std::vector<Flipbook> mFlipbooks;
        FlipbookFinder mFlipbookFinder;

        osg::ref_ptr<const osg::StateSet> mAbove;
    };
}
