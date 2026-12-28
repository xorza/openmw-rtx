#include "materialsahead.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/mirror/templates/modelmaterials.hpp>
#include <components/rtx/mirror/templates/templatewalk.hpp>
#include <components/rtx/mirror/walk/materialresolver.hpp>
#include <components/rtx/mirror/walk/sceneadopter.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/textureasks.hpp>

namespace Rtx
{
    MaterialsAhead::MaterialsAhead()
    {
        // A walk adopts a model a material at the least, so so many past the bound before it lets go of them.
        mHeld.reserve(sModelsMost + sAdoptedAWalkMost);
        mFreeSlots.reserve(sModelsMost + sAdoptedAWalkMost);
        mIndex.reserve(sModelsMost + sAdoptedAWalkMost);
        mOldest.reserve(sModelsMost + sAdoptedAWalkMost);
        mWaiting.reserve(sModelsMost);
        mSpare.reserve(sModelsMost);
        mReleasing.reserve(sModelsMost);
        // With no read between, every model waiting adopted and let go of, and then every one held.
        mGone.reserve(2 * (sModelsMost + sAdoptedAWalkMost));
        mDropping.reserve(2 * (sModelsMost + sAdoptedAWalkMost));
    }

    MaterialsAhead::~MaterialsAhead() = default;

    void MaterialsAhead::follow(const World& world, SceneDesc& scene)
    {
        mOnFrame.check();
        const std::scoped_lock lock(mMutex);
        if (mWorld == world)
            return;
        letGoOfAll(scene);
        mWorld = world;
    }

    void MaterialsAhead::read(const osg::Node& model)
    {
        const std::scoped_lock reading(mReadMutex);
        {
            const std::scoped_lock lock(mMutex);
            mDropping.swap(mGone);
        }
        mDropping.clear();

        ModelMaterials into;
        std::optional<World> world;
        {
            const std::scoped_lock lock(mMutex);
            if (!mWorld.has_value())
                return;
            if (const auto held = find(&model); held != mIndex.end())
            {
                held->mTold = ++mClock;
                return;
            }
            if (std::ranges::any_of(
                    mWaiting, [&](const ModelMaterials& waiting) { return waiting.mTemplate.get() == &model; }))
                return;
            if (mWaiting.size() == sModelsMost)
            {
                ++mDropped;
                return;
            }
            world = mWorld;
            if (!mSpare.empty())
            {
                into = std::move(mSpare.back());
                mSpare.pop_back();
            }
        }

        if (mReadWorld != world)
        {
            mWalk = std::make_unique<TemplateWalk>(world->mAbove.get());
            mContent = std::make_unique<ThreadContent>(world->mStore);
            mReadWorld = world;
        }
        into.mTemplate = &model;
        mWalk->readMaterials(model, world->mMask, into, *mContent);

        // Only a read appends, and one at a time, so the list has the room it had and the model is still unknown.
        const std::scoped_lock lock(mMutex);
        // A model that wears nothing holds nothing, and a world that moved on under the read keys otherwise.
        if (into.mReadings.empty() || mWorld != world)
        {
            spare(std::move(into));
            return;
        }
        mWaiting.push_back(std::move(into));
    }

    std::vector<MaterialsAhead::Indexed>::iterator MaterialsAhead::find(const osg::Node* const model)
    {
        const auto at = std::ranges::lower_bound(mIndex, model, {}, &Indexed::mModel);
        return at != mIndex.end() && at->mModel == model ? at : mIndex.end();
    }

    std::uint32_t MaterialsAhead::adopt(ModelMaterials&& read, SceneAdopter& into)
    {
        std::uint32_t slot = 0;
        if (mFreeSlots.empty())
        {
            slot = static_cast<std::uint32_t>(mHeld.size());
            mHeld.emplace_back();
        }
        else
        {
            slot = mFreeSlots.back();
            mFreeSlots.pop_back();
        }

        HeldModel& held = mHeld[slot];
        assert(held.mMaterials.empty() && "a slot taken that still holds materials");
        SceneDesc& scene = into.getScene();
        for (std::size_t at = 0; at < read.mReadings.size(); ++at)
        {
            const MaterialResolver::Resolved made
                = into.adoptMaterial(read.mReadings[at], read.chainOf(at), read.flippedOf(at));
            assert(made.mKey != nullptr && "a material read under no chain");
            HeldMaterial& material = held.mMaterials.emplace_back();
            material.mKey = made.mKey;
            if (made.mIndex == sNoRow)
                continue;
            material.mHidden = scene.holdMaterial(made.mIndex, HoldTier::Hidden);
            material.mAsked = scene.askMaterial(made.mIndex, sFootprintSteps - 1);
        }
        const auto materials = static_cast<std::uint32_t>(held.mMaterials.size());
        assert(materials > 0 && "a model held that wears nothing");
        mMaterialsHeld += materials;

        held.mTemplate = std::move(read.mTemplate);
        spare(std::move(read));
        const osg::Node* const model = held.mTemplate.get();
        mIndex.insert(std::ranges::lower_bound(mIndex, model, {}, &Indexed::mModel),
            Indexed{ .mModel = model, .mSlot = slot, .mTold = ++mClock });
        return materials;
    }

    void MaterialsAhead::letGo(const std::vector<Indexed>::iterator held, SceneDesc& scene)
    {
        HeldModel& model = mHeld[held->mSlot];
        for (HeldMaterial& material : model.mMaterials)
        {
            scene.unask(std::move(material.mAsked));
            scene.drop(std::move(material.mHidden));
            mReleasing.push_back(material.mKey);
        }
        mMaterialsHeld -= static_cast<std::uint32_t>(model.mMaterials.size());
        model.mMaterials.clear();
        mGone.push_back(std::move(model.mTemplate));
        mFreeSlots.push_back(held->mSlot);
        mIndex.erase(held);
    }

    void MaterialsAhead::letGoOfAll(SceneDesc& scene)
    {
        while (!mIndex.empty())
            letGo(std::prev(mIndex.end()), scene);
        for (ModelMaterials& waiting : mWaiting)
            spare(std::move(waiting));
        mWaiting.clear();
    }

    void MaterialsAhead::spare(ModelMaterials&& emptied)
    {
        if (emptied.mTemplate != nullptr)
            mGone.push_back(std::move(emptied.mTemplate));
        emptied.reuse();
        if (mSpare.size() < sModelsMost)
            mSpare.push_back(std::move(emptied));
    }

    void MaterialsAhead::collect(SceneAdopter& into)
    {
        mOnFrame.check();
        {
            const std::scoped_lock lock(mMutex);

            std::uint32_t adopted = 0;
            std::size_t taken = 0;
            while (taken < mWaiting.size() && adopted < sAdoptedAWalkMost)
                adopted += adopt(std::move(mWaiting[taken++]), into);
            mWaiting.erase(mWaiting.begin(), mWaiting.begin() + static_cast<std::ptrdiff_t>(taken));

            // **Those told longest ago, picked in one pass over the index**: a walk at the bound lets go of as many
            // models as it adopted, and a search for the longest untold for each read the index that many times.
            if (mIndex.size() > sModelsMost)
            {
                const auto over = static_cast<std::ptrdiff_t>(mIndex.size() - sModelsMost);
                mOldest.assign(mIndex.begin(), mIndex.end());
                std::ranges::partial_sort(mOldest, mOldest.begin() + over, {}, &Indexed::mTold);
                for (const Indexed& gone : std::span(mOldest).first(static_cast<std::size_t>(over)))
                    letGo(find(gone.mModel), into.getScene());
            }
        }
        release(into);
    }

    void MaterialsAhead::forget(SceneDesc& scene)
    {
        mOnFrame.check();
        const std::scoped_lock lock(mMutex);
        letGoOfAll(scene);
        mWorld.reset();
    }

    void MaterialsAhead::release(SceneAdopter& into)
    {
        mOnFrame.check();
        for (const osg::StateSet* const key : mReleasing)
            into.releaseMaterial(key);
        mReleasing.clear();
    }

    MaterialsAhead::Counts MaterialsAhead::count() const
    {
        mOnFrame.check();
        const std::scoped_lock lock(mMutex);
        return Counts{ .mModelsHeld = static_cast<std::uint32_t>(mIndex.size()),
            .mMaterialsHeld = mMaterialsHeld,
            .mModelsWaiting = static_cast<std::uint32_t>(mWaiting.size()),
            .mModelsDropped = mDropped };
    }
}
