#pragma once

#include <span>
#include <string>

#include <osg/Image>
#include <osg/Node>
#include <osg/ref_ptr>

#include <components/misc/result.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/vfs/pathutil.hpp>

namespace Resource
{
    class SceneManager;
}

namespace MWRender
{
    /// The game's own models and images, as `Rtx::CellReader` and the content's preparation ask for them.
    class SceneContent final : public Rtx::ContentSource
    {
    public:
        /// @param scenes the game's scene manager, which outlives this.
        explicit SceneContent(Resource::SceneManager& scenes)
            : mScenes(scenes)
        {
        }

        osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView path) override;

        Result<osg::ref_ptr<const osg::Image>, std::string> getImage(VFS::Path::NormalizedView path) override;

        void letGo(std::span<const std::string> paths) override;

    private:
        Resource::SceneManager& mScenes;
    };
}
