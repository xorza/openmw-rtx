#include "contentpipeline.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>

#include <components/contentstore/store.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>

#include "headersources.hpp"
#include "keptsources.hpp"

namespace MWRender
{
    ContentPipeline::ContentPipeline(const std::optional<std::filesystem::path>& store, const std::size_t threads)
        : mStore(store.has_value() ? std::make_unique<ContentStore::Store>(*store, Rtx::sContentStorePolicy) : nullptr)
        , mDay(static_cast<std::uint32_t>(
              std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now()).time_since_epoch().count()))
        , mKeptSources(mStore != nullptr ? std::make_unique<KeptSources>(*mStore, mDay) : nullptr)
        , mImages(mStore.get(), threads)
        , mModels(mStore.get(), threads)
        , mThreads(threads)
    {
    }

    ContentPipeline::~ContentPipeline() = default;

    void ContentPipeline::attach(Resource::ResourceSystem& resources)
    {
        assert(!mHands.has_value() && "a content pipeline attached to the resources twice");
        mHands.emplace(mStore.get(), mTexelPool, mThreads, &resources.getMemoryArbiter());

        // The device keeps a texture's copy, and the host its texels only until the device has it: what the renderer
        // asks of a file is derived where a loader first reads it.
        mHeaderSources = std::make_unique<HeaderSources>(*resources.getVFS(), mImages, mKeptSources.get());
        mDerivesHeaders.reset(resources.getImageManager());
        resources.getImageManager()->setModelImages(Resource::ModelImages::Headers, mHeaderSources.get());
        mDerivesModels.reset(resources.getSceneManager());
        resources.getSceneManager()->setModelDeriver(&mModels);
    }

    Rtx::TextureHands& ContentPipeline::getHands()
    {
        assert(mHands.has_value() && "the hands asked for before the resources were attached");
        return *mHands;
    }

    void ContentPipeline::takeStats(Rtx::Preprocessed& session)
    {
        session.mPrepared += getHands().takeStats();
        session.mDerived += mImages.takeStats();
        session.mDerived += mModels.takeStats();
    }

    void ContentPipeline::TakesDerivationBack::operator()(Resource::ImageManager* const images) const noexcept
    {
        images->setModelImages(Resource::ModelImages::Texels, nullptr);
    }

    void ContentPipeline::TakesDerivationBack::operator()(Resource::SceneManager* const scene) const noexcept
    {
        scene->setModelDeriver(nullptr);
    }
}
