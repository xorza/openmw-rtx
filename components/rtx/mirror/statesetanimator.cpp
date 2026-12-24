#include "statesetanimator.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <span>
#include <utility>

#include <osg/Callback>
#include <osg/Node>
#include <osg/StateSet>
#include <osg/ref_ptr>

#include <components/sceneutil/statesetupdater.hpp>

#include "flipbook.hpp"

namespace Rtx
{
    namespace
    {
        /// Every state-set controller on `node`'s two chains, into `into`, in the order the
        /// rasterizer runs them: the update traversal's chain before the cull traversal's, so a fade
        /// applied at cull lands over a glow applied at update. `NifOsg` hangs anything marked
        /// `AnimFlag_AutoPlay` from a cull callback and everything else from an update callback.
        std::size_t findUpdaters(osg::Node& node, std::span<SceneUtil::StateSetUpdater*> into)
        {
            std::size_t count = 0;
            for (osg::Callback* chain : { node.getUpdateCallback(), node.getCullCallback() })
                for (osg::Callback* callback = chain; callback != nullptr; callback = callback->getNestedCallback())
                    if (auto* updater = dynamic_cast<SceneUtil::StateSetUpdater*>(callback);
                        updater != nullptr && count < into.size())
                        into[count++] = updater;

            return count;
        }
    }

    StateSetAnimator::ChainShape StateSetAnimator::ChainShape::of(const osg::Node& node)
    {
        // Pointers down chains of one or two, against the casts `findUpdaters` takes; the update
        // chain first, as `findUpdaters` reads them.
        ChainShape shape;
        const std::array<const osg::Callback*, 2> chains{ node.getUpdateCallback(), node.getCullCallback() };
        for (std::size_t at = 0; at < chains.size(); ++at)
        {
            for (const osg::Callback* callback = chains[at]; callback != nullptr;
                callback = callback->getNestedCallback())
            {
                if (shape.mCount == sMostCallbacks)
                {
                    shape.mWhole = false;
                    return shape;
                }
                shape.mCallbacks[shape.mCount++] = callback;
            }
            if (at == 0)
                shape.mUpdates = shape.mCount;
        }
        return shape;
    }

    bool StateSetAnimator::carriesUpdater(const osg::Node& node)
    {
        for (const osg::Callback* chain : { node.getUpdateCallback(), node.getCullCallback() })
            for (const osg::Callback* callback = chain; callback != nullptr; callback = callback->getNestedCallback())
            {
                if (mUpdaterClasses.of(typeid(*callback),
                        [&] { return dynamic_cast<const SceneUtil::StateSetUpdater*>(callback) != nullptr; }))
                    return true;
            }
        return false;
    }

    StateSetAnimator::Animation StateSetAnimator::animate(
        osg::Node& node, const std::size_t placement, osg::NodeVisitor* visitor)
    {
        // Asked of every node in the graph every frame. **An entry only where a chain holds a controller of state
        // sets**: upstream hangs a light list callback on every object root (`Animation`), so a test for any callback
        // at all made an entry for every reference. A chain is read by the classes of its callbacks, each class asked
        // once.
        if (!carriesUpdater(node))
            return Animation{};

        // The casts are taken when the chains change, not per frame. The entry remembers what it
        // found and what the chains looked like when it found it; a controller swapped, appended or
        // removed under the walk changes the signature, and a node whose chains carry no updater
        // keeps a null one.
        const auto [entry, arrived] = mAnimated.reach(Placement{ .mNode = &node, .mPath = placement });
        Animated& held = entry->second;
        const ChainShape chains = ChainShape::of(node);
        if (arrived || !held.mChains.matches(chains))
        {
            held.mChains.hold(chains);

            std::array<SceneUtil::StateSetUpdater*, sMostUpdaters> found{};
            const std::size_t count = findUpdaters(node, found);

            if (count != held.mUpdaterCount
                || !std::equal(found.data(), found.data() + count, held.mUpdaters.begin(),
                    [](const SceneUtil::StateSetUpdater* probed, const osg::ref_ptr<SceneUtil::StateSetUpdater>& kept) {
                        return probed == kept.get();
                    }))
            {
                for (std::size_t at = 0; at < held.mUpdaters.size(); ++at)
                    held.mUpdaters[at] = at < count ? found[at] : nullptr;
                held.mUpdaterCount = count;
                held.mSetUp = false;

                // The flipbooks they turn, each a controller's own list, which the entry's hold on the chains keeps
                // standing: read here, where the casts are, and never per frame.
                if (!held.mFlipbooks.empty())
                    mFlipbooks.release(std::exchange(held.mFlipbooks, Run{}));
                std::array<Flipbook, sFlipbooksMost> flipbooks;
                if (const std::size_t turned = mFlipbookFinder.find(node, flipbooks); turned != 0)
                    held.mFlipbooks = mFlipbooks.allocate(std::span<const Flipbook>(flipbooks.data(), turned));
            }
        }

        const std::span<const osg::ref_ptr<SceneUtil::StateSetUpdater>> updaters(
            held.mUpdaters.data(), held.mUpdaterCount);
        assert(!updaters.empty() && "a chain that carries an updater, and none of it found");

        for (std::size_t at = 0; at < updaters.size(); ++at)
            held.mSetUp = held.mSetUp && updaters[at]->getGeneration() == held.mGenerations[at];

        // **Set up again whenever the controllers that apply to it change, or one asks to be**, so none applies to a
        // state set it did not set up: a fade after a glow would read the uniforms the glow's defaults never made, a
        // fade that went would leave its blend and alpha behind, and a glow that ended its last sheet. Reset in place
        // rather than made anew, because the address is what the material table keys the surface by.
        if (!held.mSetUp)
        {
            held.mSetUp = true;

            if (held.mStateSet == nullptr)
                held.mStateSet = new osg::StateSet;
            held.mStateSet->clear();

            // A shallow copy of what the node already wears: `applyCull` starts from an empty state set and lets the
            // rasterizer's state stack supply the rest, so a fire would lose its material along with its animation.
            // Read rather than created, because `getOrCreateStateSet` would leave an empty one on a node that had none,
            // pushed over the material a parent was contributing.
            if (const osg::StateSet* base = node.getStateSet(); base != nullptr)
            {
                held.mStateSet->merge(*base);

                // `merge` leaves the bin to the set merged into.
                held.mStateSet->setRenderingHint(base->getRenderingHint());
                held.mStateSet->setRenderBinDetails(base->getBinNumber(), base->getBinName(), base->getRenderBinMode());
                held.mStateSet->setNestRenderBins(base->getNestRenderBins());
            }
            for (const osg::ref_ptr<SceneUtil::StateSetUpdater>& updater : updaters)
                updater->setDefaults(held.mStateSet);
        }

        for (std::size_t at = 0; at < updaters.size(); ++at)
        {
            updaters[at]->apply(held.mStateSet, visitor);
            held.mGenerations[at] = updaters[at]->getGeneration();
        }
        return Animation{ .mStateSet = held.mStateSet, .mFlipbooks = held.mFlipbooks };
    }

    void StateSetAnimator::retire(Released& released)
    {
        mAnimated.retire(released, [&](const Animated& gone) {
            released.keep(gone.mStateSet);
            if (!gone.mFlipbooks.empty())
                mFlipbooks.release(gone.mFlipbooks);
            for (const osg::ref_ptr<SceneUtil::StateSetUpdater>& updater : gone.mUpdaters)
                released.keep(updater);
            for (const osg::ref_ptr<const osg::Callback>& callback : gone.mChains.mCallbacks)
                released.keep(callback);
        });
    }
}
