#pragma once

#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/niffilemanager.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/resource/sptfilemanager.hpp>
#include <components/vfs/manager.hpp>

namespace Rtx::Testing
{
    /// A scene manager over an empty archive, and the managers it reads through.
    class EmptyScenes
    {
    public:
        EmptyScenes()
        {
            // The programs are the rasterizer's, and an empty archive holds none of them.
            mScenes.setModelPrograms(Resource::ModelPrograms::Omitted);
        }

        EmptyScenes(const EmptyScenes&) = delete;
        EmptyScenes& operator=(const EmptyScenes&) = delete;
        ~EmptyScenes() = default;

        Resource::SceneManager& get() { return mScenes; }

    private:
        VFS::Manager mVfs;
        Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };
        Resource::ImageManager mImages{ &mVfs, mBudget };
        Resource::NifFileManager mNifs{ &mVfs, mBudget, nullptr };
        Resource::BgsmFileManager mMaterials{ &mVfs, 0 };
        Resource::SptFileManager mTrees{ &mVfs, 0 };
        Resource::SceneManager mScenes{ &mVfs, &mImages, &mNifs, &mMaterials, &mTrees, mBudget };
    };
}
