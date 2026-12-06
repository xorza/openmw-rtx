#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

#include <osg/Callback>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/rtx/common/classanswers.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/common/steadymap.hpp>
#include <components/sceneutil/statesetupdater.hpp>

#include "flipbook.hpp"
#include "mirroridentity.hpp"
#include "mirrorpass.hpp"
#include "released.hpp"

namespace Rtx
{
    /// **The state sets the graph's controllers write, one a placement of a node**: which nodes carry a controller
    /// of state sets, the state set each placement's controllers are applied to every frame, and the flipbooks
    /// among them. Apart from the materials read off those state sets (`MaterialResolver`), none of which it reads:
    /// it is asked of every node of every walk, and answers nothing for nearly all of them.
    class StateSetAnimator
    {
    public:
        explicit StateSetAnimator(const MirrorPass& pass)
            : mAnimated(pass)
        {
        }

        /// What `animate` answers for a node: the state set its controllers wrote this frame, null where none writes
        /// one, and the flipbooks among those controllers, a run of `flipbooks()` that the link made of the state
        /// set carries (`Shading::mFlipbooks`).
        struct Animation
        {
            const osg::StateSet* mStateSet = nullptr;
            Run mFlipbooks{};
        };

        /// The state set a controller wrote over `node` this frame, or null where none writes one, which is nearly
        /// every node in a cell. One per placement of the node, rewritten in place, so a material keyed on its address
        /// is the same material next frame.
        ///
        /// **A node standing under one needs none of its own**: `ChainKeys` keys a material by every state set on its
        /// chain that states anything, so the shape under `SceneUtil::addEnchantedGlow`'s sheet, whose own state set
        /// every instance of the model shares, is one material under the glow and another beside it, and `resolve`
        /// reads it again each frame its chain stands under a controller (`Shading::mAnimatedThrough`).
        ///
        /// **Per placement and not per node**, because `SceneUtil::CopyOp` shares a drawable between the clones of a
        /// model, and a template node stands under every reference walked from it: one state set for two enchantments
        /// on one base model showed whichever was applied last.
        ///
        /// @param placement the identity of the path the walk reached `node` by, which tells its placements apart.
        Animation animate(osg::Node& node, std::size_t placement, osg::NodeVisitor* visitor);

        /// The flipbooks of every animated state set, which an `Animation::mFlipbooks` is a run of.
        std::span<const Flipbook> flipbooks() const { return mFlipbooks.getAll(); }

        /// Drops every entry neither this epoch nor a hold keeps: keyed on a node the graph can drop, and a state
        /// set held past its node holds the textures in it alive too. What each held goes to `released`.
        void retire(Released& released);

        /// Reserves room for `placements` animated placements, so no frame rehashes the map.
        void reserve(std::size_t placements)
        {
            mAnimated.reserve(placements);
            mFlipbooks.reserve(static_cast<std::uint32_t>(placements));
        }

        /// `Kept::getPastRoom`, of the animated placements.
        std::uint32_t getPastRoom() const { return mAnimated.getPastRoom(); }

    private:
        /// How many controllers one node's chains are applied from: an actor's root carries a glow
        /// and a fade at the most, and a controller past these is left unapplied.
        static constexpr std::size_t sMostUpdaters = 4;

        /// What hangs on a node's two chains, exactly: each chain's callbacks in order, and how many
        /// are the update chain's. A callback moved from one chain to the other, added, removed or
        /// swapped makes another shape, where a mix of the pointers into one number could not tell
        /// a cull chain `A→B` from a cull chain `A` beside an update chain `B`.
        struct ChainShape
        {
            /// The callbacks a shape holds; a node whose chains hold more is read again every frame.
            static constexpr std::size_t sMostCallbacks = 8;

            std::array<const osg::Callback*, sMostCallbacks> mCallbacks{};
            std::uint8_t mCount = 0;
            std::uint8_t mUpdates = 0;

            /// False where the chains held more than the shape has room for.
            bool mWhole = true;

            /// The shape of `node`'s chains now.
            static ChainShape of(const osg::Node& node);
        };

        /// A `ChainShape` an entry keeps: the callbacks held, so no address in it is handed to
        /// another callback while the entry stands (`ByAddress`), where a callback the game freed
        /// and a new one made at its address passed for the chains as they were. The shape each
        /// frame probes stays raw, and is held only where it changed.
        struct HeldChains
        {
            std::array<osg::ref_ptr<const osg::Callback>, ChainShape::sMostCallbacks> mCallbacks{};
            std::uint8_t mCount = 0;
            std::uint8_t mUpdates = 0;
            bool mWhole = true;

            /// Whether the chains are as they were: never where either shape was cut short.
            bool matches(const ChainShape& shape) const
            {
                return mWhole && shape.mWhole && mCount == shape.mCount && mUpdates == shape.mUpdates
                    && std::equal(mCallbacks.begin(), mCallbacks.begin() + mCount, shape.mCallbacks.begin(),
                        [](const osg::ref_ptr<const osg::Callback>& held, const osg::Callback* probed) {
                            return held.get() == probed;
                        });
            }

            /// Holds `shape`'s callbacks, and none past them.
            void hold(const ChainShape& shape)
            {
                for (std::size_t at = 0; at < mCallbacks.size(); ++at)
                    mCallbacks[at] = at < shape.mCount ? shape.mCallbacks[at] : nullptr;
                mCount = shape.mCount;
                mUpdates = shape.mUpdates;
                mWhole = shape.mWhole;
            }
        };

        /// Where an animated state set stands: a node, and the identity of the path the walk reached
        /// it by. Looked up by the address, and held by `Placed`, which keeps the node so its
        /// address cannot be handed to another while the entry stands (`ByAddress`).
        struct Placement
        {
            const osg::Node* mNode;
            std::size_t mPath;
        };

        struct Placed
        {
            explicit Placed(const Placement& at)
                : mNode(at.mNode)
                , mPath(at.mPath)
            {
            }

            osg::ref_ptr<const osg::Node> mNode;
            std::size_t mPath;

            /// What a sweep keeps of an entry it erases: the node.
            friend void keepKey(Released& released, const Placed& placed) { released.keep(placed.mNode); }
        };

        struct ByPlacement
        {
            using is_transparent = void;

            static std::size_t hash(const osg::Node* node, std::size_t path)
            {
                return std::hash<const osg::Node*>{}(node) ^ (path * 0x9e3779b97f4a7c15ull);
            }

            std::size_t operator()(const Placed& placed) const { return hash(placed.mNode.get(), placed.mPath); }
            std::size_t operator()(const Placement& at) const { return hash(at.mNode, at.mPath); }

            bool operator()(const Placed& left, const Placed& right) const
            {
                return left.mNode == right.mNode && left.mPath == right.mPath;
            }
            bool operator()(const Placed& left, const Placement& right) const
            {
                return left.mNode.get() == right.mNode && left.mPath == right.mPath;
            }
            bool operator()(const Placement& left, const Placed& right) const { return operator()(right, left); }
        };

        /// The state set a node's controllers write into at one placement, kept so that the
        /// address a material is keyed on is the same one next frame. See `animate`. An entry like
        /// any other, so the map sweeps it by the reach every entry carries.
        struct Animated
        {
            Reach mReach;

            osg::ref_ptr<osg::StateSet> mStateSet;

            /// The controllers found on the node's callback chains, in the order the rasterizer runs
            /// them, and what the chains looked like when they were found. None where the node is
            /// animated by an ancestor alone.
            std::array<osg::ref_ptr<SceneUtil::StateSetUpdater>, sMostUpdaters> mUpdaters{};
            std::size_t mUpdaterCount = 0;
            bool mSetUp = false;

            /// Each updater's `getGeneration` when this last applied it. An updater resets itself
            /// to change its defaults — a glow's end, a glow's new colour — and the node's own
            /// update consumes that before the walk applies it here, so the state set held here
            /// hears it by the number alone.
            std::array<std::uint32_t, sMostUpdaters> mGenerations{};
            HeldChains mChains;

            /// The flipbooks among `mUpdaters`, a run of `mFlipbooks`, read when the updaters are found.
            Run mFlipbooks{};
        };

        /// Reads a whole material off the chain, which is what an arrival and a rewrite both want.
        ///
        /// @param keeps what the material keeps: a row of `mWorns` for a chain a controller stands on and none for
        ///        any other, and the frames held ahead, taken or given back here as the chain's flipbooks say.

        /// The flipbooks of every animated state set, a run an entry of `mAnimated` (`Animated::mFlipbooks`).
        RunBuffer<Flipbook> mFlipbooks;

        /// Owning for the same reason the identity maps are: a node freed and replaced at the same
        /// address would otherwise be handed the state set the first one's controllers were writing.
        Kept<SteadyMap<Placed, Animated, ByPlacement, ByPlacement>> mAnimated;

        /// Whether a callback class is a state set's controller (`SceneUtil::StateSetUpdater`), asked of each class
        /// once: `carriesUpdater`.
        ClassAnswers<bool, 64> mUpdaterClasses;

        /// Reads the flipbooks of a node whose controllers `animate` found.
        FlipbookFinder mFlipbookFinder;

        /// Whether either of `node`'s chains holds a state set's controller, by the classes of its
        /// callbacks (`mUpdaterClasses`).
        bool carriesUpdater(const osg::Node& node);
    };
}
